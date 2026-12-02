package dev.micpick.session

import dev.micpick.audio.LevelMeter
import dev.micpick.audio.InputMode
import dev.micpick.audio.MicSource
import dev.micpick.audio.PcmSource
import dev.micpick.audio.Profile
import dev.micpick.audio.StreamFormat
import dev.micpick.audio.Volume
import dev.micpick.audio.FormatSelector
import dev.micpick.protocol.Audio
import dev.micpick.protocol.Bye
import dev.micpick.protocol.Codec
import dev.micpick.protocol.Control
import dev.micpick.protocol.ControlCommand
import dev.micpick.protocol.DecodeResult
import dev.micpick.protocol.ErrorMsg
import dev.micpick.protocol.FrameReader
import dev.micpick.protocol.Hello
import dev.micpick.protocol.HelloAck
import dev.micpick.protocol.Message
import dev.micpick.protocol.Ping
import dev.micpick.protocol.Pong
import dev.micpick.protocol.Proto
import dev.micpick.protocol.Stats
import dev.micpick.protocol.Status
import dev.micpick.protocol.StreamStart
import dev.micpick.protocol.StreamStartAck
import dev.micpick.protocol.StreamStop
import dev.micpick.transport.Connector
import dev.micpick.transport.Link
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import java.io.IOException
import java.security.SecureRandom
import java.util.concurrent.Executors
import java.util.concurrent.ScheduledExecutorService
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread

enum class LinkState { IDLE, CONNECTING, HANDSHAKING, READY, STREAMING, RECONNECT_WAIT }

data class SessionState(
    val link: LinkState = LinkState.IDLE,
    val target: String? = null,
    val serverName: String? = null,
    val micWanted: Boolean = false,
    val format: StreamFormat? = null,
    val peakDb: Float = LevelMeter.FLOOR_DB,
    val rmsDb: Float = LevelMeter.FLOOR_DB,
    val rttMs: Float? = null,
    val packetsSent: Long = 0,
    val packetsDropped: Long = 0,
    val sendKbps: Float = 0f,
    val queueMs: Int = 0,
    val pcStats: Stats? = null,
    val reconnectAttempt: Int = 0,
    val retryInMs: Long = 0,
    val lastError: String? = null,
)

/** Settings read each time a stream starts. */
data class StreamSettings(
    val profile: Profile = Profile.BALANCED,
    val rateOverride: Int? = null,
    val micSource: MicSource = MicSource.VOICE_RECOGNITION,
    val synthetic: Boolean = false,
    val inputMode: InputMode = InputMode.MIC,
    /** Send volume in percent (Volume); applied live, never restarts the stream. */
    val micVolume: Int = 100,
    val deviceVolume: Int = 100,
) {
    /** Mic + phone audio go as two channels; the test tone is always mono. */
    val stereo: Boolean get() = inputMode == InputMode.BOTH && !synthetic
}

/** Timing constants (PROTOCOL.md §4); overridable for tests. */
data class Timing(
    val pingIntervalMs: Long = 1000,
    val peerTimeoutMs: Long = 4000,
    val backoffMs: List<Long> = listOf(500, 1000, 2000, 4000, 5000),
    val maxQueueMs: Int = 200,
)

/** Platform hooks, so the session logic runs (and is tested) on a plain JVM. */
class SessionDeps(
    val deviceName: String,
    val appVersion: String,
    val phoneRateMask: () -> Long,
    val settings: () -> StreamSettings,
    val canRecord: () -> Boolean,
    val sourceFactory: (StreamFormat, StreamSettings) -> PcmSource,
    val onAudioThreadStart: () -> Unit = {},
    val log: (String) -> Unit = {},
    val nanoTime: () -> Long = System::nanoTime,
)

/**
 * Phone-side connection manager: owns the RFCOMM link, handshake, heartbeat, streaming and
 * automatic reconnection (PROTOCOL.md §6.1). Thread-safe; all public methods return immediately.
 */
class MicSession(private val deps: SessionDeps, private val timing: Timing = Timing()) {
    private val lock = Object()
    private val _state = MutableStateFlow(SessionState())
    val state: StateFlow<SessionState> = _state.asStateFlow()

    // Guarded by lock.
    private var wantConnected = false
    private var generation = 0
    private var connector: Connector? = null
    private var conn: Connection? = null
    private var sessionId = 0L
    private var nextStreamId = 0

    @Volatile private var micWanted = false

    // ---- public API ---------------------------------------------------------------------

    fun connect(target: Connector) {
        synchronized(lock) {
            stopLocked()
            wantConnected = true
            val gen = ++generation
            connector = target
            sessionId = SecureRandom().nextLong()
            _state.value = SessionState(link = LinkState.CONNECTING, target = target.targetName, micWanted = micWanted)
            thread(name = "micpick-link", isDaemon = true) { linkLoop(target, gen) }
        }
    }

    fun disconnect() {
        synchronized(lock) {
            micWanted = false
            stopLocked()
        }
        _state.update { it.copy(micWanted = false) }
    }

    fun setMicEnabled(on: Boolean) {
        micWanted = on
        _state.update { it.copy(micWanted = on, lastError = if (on) null else it.lastError) }
        val c = synchronized(lock) { conn } ?: return
        if (on) c.startStream() else c.stopStream(STOP_USER)
    }

    /** Re-reads settings: restarts the current stream if the format changed. */
    fun settingsChanged() {
        val c = synchronized(lock) { conn } ?: return
        if (micWanted) c.restartStreamIfChanged()
    }

    private fun stopLocked() {
        if (!wantConnected) return
        wantConnected = false
        connector?.cancel()
        conn?.let { c -> thread(name = "micpick-close", isDaemon = true) { c.closeGracefully(BYE_USER) } }
        lock.notifyAll()
    }

    private fun isCurrent(gen: Int) = synchronized(lock) { wantConnected && gen == generation }

    private fun updateIf(gen: Int, f: (SessionState) -> SessionState) {
        synchronized(lock) { if (gen != generation) return }
        _state.update(f)
    }

    // ---- connection loop ----------------------------------------------------------------

    private fun linkLoop(target: Connector, gen: Int) {
        var attempt = 0
        while (isCurrent(gen)) {
            updateIf(gen) { it.copy(link = LinkState.CONNECTING, reconnectAttempt = attempt, retryInMs = 0) }
            var fatal = false
            try {
                val link = target.connect()
                val c = synchronized(lock) {
                    if (!(wantConnected && gen == generation)) null
                    else Connection(gen, link).also { conn = it }
                }
                if (c == null) {
                    link.close()
                    break
                }
                deps.log("connected to ${link.peerName}")
                updateIf(gen) { it.copy(link = LinkState.HANDSHAKING) }
                val end = c.run()
                if (end.handshakeOk) attempt = 0
                fatal = end.fatal
                if (end.error != null) updateIf(gen) { it.copy(lastError = end.error) }
            } catch (e: IOException) {
                deps.log("connect failed: ${e.message}")
                updateIf(gen) { it.copy(lastError = e.message) }
            } catch (e: SecurityException) {
                // Permission revoked or missing: retrying cannot help. Never let it kill the app.
                deps.log("permission error: ${e.message}")
                updateIf(gen) { it.copy(lastError = "Bluetooth permission denied. Grant \"Nearby devices\" and try again.") }
                fatal = true
            } catch (e: Exception) {
                // Any other platform/vendor stack failure: report it and retry with backoff.
                deps.log("unexpected error: $e")
                updateIf(gen) { it.copy(lastError = "Bluetooth error: ${e.message ?: e.javaClass.simpleName}") }
            } finally {
                synchronized(lock) { if (conn?.gen == gen) conn = null }
            }
            if (fatal) {
                synchronized(lock) { if (gen == generation) wantConnected = false }
                break
            }
            if (!isCurrent(gen)) break
            val delay = timing.backoffMs[minOf(attempt, timing.backoffMs.size - 1)]
            attempt++
            updateIf(gen) {
                it.copy(link = LinkState.RECONNECT_WAIT, reconnectAttempt = attempt, retryInMs = delay,
                    format = null, sendKbps = 0f, queueMs = 0)
            }
            synchronized(lock) {
                val until = deps.nanoTime() + delay * 1_000_000
                while (wantConnected && gen == generation) {
                    val left = (until - deps.nanoTime()) / 1_000_000
                    if (left <= 0) break
                    lock.wait(left)
                }
            }
        }
        updateIf(gen) { it.copy(link = LinkState.IDLE, format = null, sendKbps = 0f, queueMs = 0, retryInMs = 0) }
    }

    private class EndInfo(val handshakeOk: Boolean, val fatal: Boolean, val error: String?)

    /** One live RFCOMM connection. */
    private inner class Connection(val gen: Int, private val link: Link) {
        private val queue = OutboundQueue(10)
        private val reader = FrameReader()
        private val pendingPings = HashMap<Long, Long>()
        private var nextPingId = 1L
        private var pingSentAt = 0L
        @Volatile private var lastRxNs = deps.nanoTime()
        @Volatile private var closed = false
        @Volatile private var ready = false
        @Volatile private var pcRateMask = 0L
        @Volatile private var pcCodecMask = 0L
        private var handshakeOk = false
        private var fatal = false
        private var error: String? = null
        private var sender: Thread? = null
        private var watchdog: ScheduledExecutorService? = null

        // Streaming state, guarded by `this`.
        private var capture: CaptureWorker? = null
        private var streamFormat: StreamFormat? = null
        private var streamSettings: StreamSettings? = null
        private var streamId = 0

        // Counters for the once-per-second rate display.
        @Volatile private var bytesSent = 0L
        private var lastBytes = 0L
        private var lastStatNs = deps.nanoTime()

        fun run(): EndInfo {
            sender = thread(name = "micpick-send", isDaemon = true) { sendLoop() }
            val rateMask = if (deps.settings().synthetic) 0xFL else deps.phoneRateMask()
            queue.offerControl(Codec.encode(Hello(sessionId, Proto.CODEC_MASK_PCM16, rateMask,
                deps.deviceName, deps.appVersion)))
            watchdog = Executors.newSingleThreadScheduledExecutor { r -> Thread(r, "micpick-watchdog").apply { isDaemon = true } }
                .also {
                    // An exception escaping a scheduled task silently cancels it (heartbeat would stop).
                    it.scheduleWithFixedDelay({
                        try { tick() } catch (e: Exception) { fail("Internal error: ${e.message ?: e.javaClass.simpleName}") }
                    }, 100, 100, TimeUnit.MILLISECONDS)
                }
            val buf = ByteArray(4096)
            try {
                while (!closed) {
                    val n = link.input.read(buf)
                    if (n < 0) break
                    val now = deps.nanoTime()
                    reader.feed(buf, 0, n)
                    while (true) {
                        val f = reader.next() ?: break
                        lastRxNs = now
                        if (f.version != Proto.VERSION) {
                            fail("PC uses unsupported protocol version ${f.version}", fatal = true)
                            break
                        }
                        when (val d = Codec.decodePayload(f.type, f.payload)) {
                            is DecodeResult.Ok -> handle(d.message, now)
                            else -> {} // unknown types ignored, malformed dropped
                        }
                    }
                }
            } catch (e: IOException) {
                if (!closed) error = error ?: "Connection lost: ${e.message}"
            } catch (e: Exception) {
                if (!closed) error = error ?: "Connection error: ${e.message ?: e.javaClass.simpleName}"
            }
            if (error == null && !closed) error = "Connection closed by PC"
            close()
            return EndInfo(handshakeOk, fatal, error)
        }

        private fun fail(msg: String, fatal: Boolean = false) {
            error = msg
            this.fatal = this.fatal || fatal
            close()
        }

        private fun handle(m: Message, rxNs: Long) {
            when (m) {
                is HelloAck -> when (m.status) {
                    Status.OK -> {
                        handshakeOk = true
                        pcRateMask = m.rateMask
                        pcCodecMask = m.codecMask
                        ready = true
                        deps.log("handshake OK with ${m.serverName}")
                        updateIf(gen) { it.copy(link = LinkState.READY, serverName = m.serverName, lastError = null, reconnectAttempt = 0) }
                        if (micWanted) startStream()
                    }
                    Status.VERSION_UNSUPPORTED -> fail("PC app is incompatible: ${Status.name(m.status)}", fatal = true)
                    else -> fail("PC refused connection: ${Status.name(m.status)}")
                }
                is StreamStartAck -> if (m.status != Status.OK) {
                    val active = synchronized(this) { m.streamId == streamId && capture != null }
                    if (active) {
                        micWanted = false
                        stopStream(STOP_ERROR)
                        updateIf(gen) { it.copy(micWanted = false, lastError = Status.name(m.status)) }
                    }
                }
                is Control -> when (m.command) {
                    ControlCommand.START_MIC -> setMicEnabled(true)
                    ControlCommand.STOP_MIC -> setMicEnabled(false)
                    ControlCommand.SET_PROFILE -> remoteProfile?.invoke(Profile.fromId(m.arg))
                }
                is Ping -> queue.offerControl(Codec.encode(Pong(m.pingId, m.t1, rxNs, deps.nanoTime())))
                is Pong -> {
                    val t1 = synchronized(pendingPings) { pendingPings.remove(m.pingId) }
                    if (t1 != null && t1 == m.t1) {
                        val rtt = (rxNs - m.t1) - (m.t3 - m.t2)
                        if (rtt >= 0) updateIf(gen) { it.copy(rttMs = rtt / 1e6f) }
                    }
                }
                is Stats -> updateIf(gen) { it.copy(pcStats = m) }
                is Bye -> {
                    error = when (m.reason) {
                        1 -> "PC app closed"
                        3 -> "Replaced by a newer connection"
                        else -> "PC disconnected"
                    }
                    close()
                }
                is ErrorMsg -> updateIf(gen) { it.copy(lastError = "PC error ${m.code}: ${m.message}") }
                else -> {}
            }
        }

        private fun tick() {
            if (closed) return
            val now = deps.nanoTime()
            if (now - lastRxNs > timing.peerTimeoutMs * 1_000_000) {
                deps.log("heartbeat timeout")
                fail("No response from PC (timeout)")
                return
            }
            if (now - pingSentAt >= timing.pingIntervalMs * 1_000_000) {
                pingSentAt = now
                val id = nextPingId++
                val t1 = deps.nanoTime()
                synchronized(pendingPings) {
                    pendingPings[id] = t1
                    pendingPings.keys.removeAll { id - it > 16 }
                }
                queue.offerControl(Codec.encode(Ping(id, t1)))
            }
            if (now - lastStatNs >= 1_000_000_000L) {
                val b = bytesSent
                val kbps = (b - lastBytes) * 8f / ((now - lastStatNs) / 1e9f) / 1000f
                lastBytes = b
                lastStatNs = now
                val fmt = synchronized(this) { streamFormat }
                val qms = fmt?.let { (queue.audioDepth * it.frameMs).toInt() } ?: 0
                updateIf(gen) { it.copy(sendKbps = kbps, queueMs = qms, packetsDropped = queue.droppedAudio) }
            }
        }

        private fun sendLoop() {
            try {
                while (true) {
                    val f = queue.take(250) ?: if (closed) break else continue
                    link.output.write(f)
                    bytesSent += f.size
                }
                link.output.flush()
            } catch (e: Exception) {
                if (!closed) fail("Send failed: ${e.message ?: e.javaClass.simpleName}")
            }
        }

        fun startStream() {
            synchronized(this) {
                if (!ready || closed || capture != null) return
                val s = deps.settings()
                val phoneMask = if (s.synthetic) 0xFL else deps.phoneRateMask()
                if (pcCodecMask and Proto.CODEC_MASK_PCM16 == 0L) {
                    reportStreamError("PC does not accept PCM audio")
                    return
                }
                val fmt = FormatSelector.select(s.profile, s.rateOverride, phoneMask, pcRateMask, s.synthetic, s.stereo)
                if (fmt == null) {
                    reportStreamError("No sample rate supported by both phone and PC")
                    return
                }
                if (!s.synthetic && !deps.canRecord()) {
                    reportStreamError("Microphone permission not granted")
                    return
                }
                streamId = (nextStreamIdInc()) and 0xFFFF
                streamFormat = fmt
                streamSettings = s
                queue.clearAudio()
                queue.audioCapacity = maxOf(2, (timing.maxQueueMs / fmt.frameMs).toInt())
                queue.offerControl(Codec.encode(StreamStart(streamId, Proto.CODEC_PCM16, fmt.channels, fmt.sampleRate.toLong(),
                    fmt.frameSamples, fmt.payloadBitrate.toLong(), s.profile.id, if (s.synthetic) 1 else s.inputMode.wireSource)))
                capture = CaptureWorker(this, streamId, fmt, s).also { it.start() }
                deps.log("stream $streamId started: ${fmt.sampleRate} Hz, ${fmt.frameSamples} samples/packet")
            }
            updateIf(gen) { it.copy(link = LinkState.STREAMING, format = streamFormat, packetsSent = 0) }
        }

        fun stopStream(reason: Int) {
            val w: CaptureWorker
            synchronized(this) {
                w = capture ?: return
                capture = null
                streamFormat = null
                queue.clearAudio()
                queue.offerControl(Codec.encode(StreamStop(streamId, reason)))
            }
            w.stop()
            updateIf(gen) {
                it.copy(link = if (ready && !closed) LinkState.READY else it.link, format = null,
                    peakDb = LevelMeter.FLOOR_DB, rmsDb = LevelMeter.FLOOR_DB)
            }
        }

        fun restartStreamIfChanged() {
            val cur = synchronized(this) { streamFormat } ?: return
            val s = deps.settings()
            val phoneMask = if (s.synthetic) 0xFL else deps.phoneRateMask()
            val next = FormatSelector.select(s.profile, s.rateOverride, phoneMask, pcRateMask, s.synthetic, s.stereo)
            val curInput = synchronized(this) { streamSettings }
            if (next != cur || s.inputMode != curInput?.inputMode || s.micSource != curInput.micSource) {
                stopStream(STOP_RECONFIGURE)
                startStream()
            }
        }

        private fun reportStreamError(msg: String) {
            micWanted = false
            updateIf(gen) { it.copy(micWanted = false, lastError = msg) }
        }

        /** Called on the capture thread when the audio source fails. */
        fun onCaptureFailed(worker: CaptureWorker, msg: String) {
            val mine = synchronized(this) { capture === worker }
            if (!mine) return
            stopStream(STOP_ERROR)
            reportStreamError(msg)
        }

        fun offerAudio(frame: ByteArray) {
            queue.offerAudio(frame)
        }

        fun closeGracefully(byeReason: Int) {
            if (closed) return
            synchronized(this) { capture }?.let { stopStream(STOP_USER) }
            queue.clearAudio()
            queue.offerControl(Codec.encode(Bye(byeReason)))
            queue.awaitDrained(300)
            Thread.sleep(50) // let the writer finish the last write() before the socket closes
            close()
        }

        fun close() {
            if (closed) return
            closed = true
            ready = false
            val w = synchronized(this) {
                val c = capture
                capture = null
                streamFormat = null
                c
            }
            w?.stop() // outside the lock: the capture thread may be waiting for it
            queue.close()
            watchdog?.shutdownNow()
            link.close() // unblocks the reader and writer
        }
    }

    private fun nextStreamIdInc(): Int = synchronized(lock) { ++nextStreamId }

    /** Set by the owner to apply a profile requested by the PC (persists the setting, then restarts). */
    @Volatile var remoteProfile: ((Profile) -> Unit)? = null

    /** Capture thread: source -> PCM16 frames -> AUDIO packets -> outbound queue. */
    private inner class CaptureWorker(
        private val conn: Connection,
        private val streamId: Int,
        private val fmt: StreamFormat,
        private val settings: StreamSettings,
    ) {
        @Volatile private var running = true
        private var t: Thread? = null

        fun start() {
            t = thread(name = "micpick-capture", isDaemon = true) { loop() }
        }

        fun stop() {
            running = false
            val th = t ?: return
            if (th !== Thread.currentThread()) th.join(1000)
        }

        private fun loop() {
            deps.onAudioThreadStart()
            val src = try {
                deps.sourceFactory(fmt, settings)
            } catch (e: Exception) {
                conn.onCaptureFailed(this, e.message ?: "Cannot start audio capture")
                return
            }
            try {
                src.start()
            } catch (e: Exception) {
                runCatching { src.stop() }  // release whatever the source already opened
                conn.onCaptureFailed(this, e.message ?: "Cannot start audio capture")
                return
            }
            val samples = ShortArray(fmt.frameSamples * fmt.channels)  // interleaved when stereo
            var seq = 0L
            var sent = 0L
            var lastUi = 0L
            var peak = LevelMeter.FLOOR_DB
            var rms = LevelMeter.FLOOR_DB
            try {
                while (running) {
                    val t = src.read(samples)
                    if (!running) break
                    if (!fmt.synthetic) deps.settings().let {
                        Volume.apply(samples, fmt.channels, settings.inputMode, it.micVolume, it.deviceVolume)
                    }
                    val bytes = ByteArray(samples.size * 2)
                    LevelMeter.toBytesLe(samples, bytes)
                    conn.offerAudio(Codec.encode(Audio(streamId, seq, t, fmt.frameSamples, bytes)))
                    seq = (seq + 1) and 0xFFFFFFFFL
                    sent++
                    val (p, r) = LevelMeter.measure(samples)
                    peak = maxOf(peak, p)
                    rms = maxOf(rms, r)
                    val now = deps.nanoTime()
                    if (now - lastUi > 50_000_000L) { // ~20 Hz meter updates
                        lastUi = now
                        val pk = peak
                        val rm = rms
                        val n = sent
                        _state.update { it.copy(peakDb = pk, rmsDb = rm, packetsSent = n) }
                        peak = LevelMeter.FLOOR_DB
                        rms = LevelMeter.FLOOR_DB
                    }
                }
            } catch (e: Exception) {
                if (running) conn.onCaptureFailed(this, e.message ?: "Audio capture failed")
            } finally {
                src.stop()
            }
        }
    }

    companion object {
        const val STOP_USER = 0
        const val STOP_ERROR = 1
        const val STOP_RECONFIGURE = 2
        const val BYE_USER = 0
    }
}
