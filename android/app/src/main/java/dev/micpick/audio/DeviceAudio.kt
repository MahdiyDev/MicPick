package dev.micpick.audio

import android.annotation.SuppressLint
import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioPlaybackCaptureConfiguration
import android.media.AudioRecord
import android.media.projection.MediaProjection
import android.os.Build
import androidx.annotation.RequiresApi

/**
 * Captures what other apps play on the phone (media, games, unknown usage) with Android's
 * playback capture API (Android 10+). Apps that opt out and call audio are never captured.
 * Reads are non-blocking: playback capture may deliver nothing while the phone is silent.
 */
@RequiresApi(Build.VERSION_CODES.Q)
class PlaybackCapture(projection: MediaProjection, sampleRate: Int) {
    private val record: AudioRecord
    private val buffer = JitterBuffer(sampleRate)
    private val chunk = ShortArray(sampleRate / 50)

    init {
        val config = AudioPlaybackCaptureConfiguration.Builder(projection)
            .addMatchingUsage(AudioAttributes.USAGE_MEDIA)
            .addMatchingUsage(AudioAttributes.USAGE_GAME)
            .addMatchingUsage(AudioAttributes.USAGE_UNKNOWN)
            .build()
        val format = AudioFormat.Builder()
            .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
            .setSampleRate(sampleRate)
            .setChannelMask(AudioFormat.CHANNEL_IN_MONO)
            .build()
        val min = AudioRecord.getMinBufferSize(sampleRate, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT)
        record = buildRecord(config, format, maxOf(min, sampleRate / 5 * 2))
        if (record.state != AudioRecord.STATE_INITIALIZED) {
            record.release()
            throw AudioCaptureException("Cannot capture device audio")
        }
    }

    @SuppressLint("MissingPermission") // RECORD_AUDIO is checked before any stream starts
    private fun buildRecord(config: AudioPlaybackCaptureConfiguration, format: AudioFormat, bytes: Int) =
        AudioRecord.Builder().setAudioFormat(format).setBufferSizeInBytes(bytes).setAudioPlaybackCaptureConfig(config).build()

    fun start() = record.startRecording()

    fun stop() {
        try { record.stop() } catch (_: IllegalStateException) {}
        record.release()
    }

    /** Fills [out] with the oldest captured samples; missing samples (silence/underrun) are zero. */
    fun take(out: ShortArray) {
        while (true) {
            val n = record.read(chunk, 0, chunk.size, AudioRecord.READ_NON_BLOCKING)
            if (n <= 0) break
            buffer.push(chunk, n)
        }
        buffer.take(out)
    }
}

/** Device audio only, paced by the monotonic clock (capture may stall while nothing plays). */
@RequiresApi(Build.VERSION_CODES.Q)
class DeviceAudioSource(private val capture: PlaybackCapture, private val sampleRate: Int) : PcmSource {
    private var startNs = 0L
    private var frames = 0L

    override fun start() {
        capture.start()
        startNs = System.nanoTime()
        frames = 0
    }

    override fun read(out: ShortArray): Long {
        val captureNs = startNs + frames * 1_000_000_000L / sampleRate
        val readyNs = startNs + (frames + out.size) * 1_000_000_000L / sampleRate
        val waitNs = readyNs - System.nanoTime()
        if (waitNs > 0) Thread.sleep(waitNs / 1_000_000, (waitNs % 1_000_000).toInt())
        capture.take(out)
        frames += out.size
        return captureNs
    }

    override fun stop() = capture.stop()
}

/**
 * Microphone (sets the pace) and device audio as one stereo stream: left = mic, right = device.
 * Kept apart so the PC can process the voice alone and let the user listen to either part.
 */
@RequiresApi(Build.VERSION_CODES.Q)
class StereoSource(
    private val mic: MicCapture,
    private val capture: PlaybackCapture,
    frameSamples: Int,
) : PcmSource {
    private val left = ShortArray(frameSamples)
    private val right = ShortArray(frameSamples)

    override fun start() {
        mic.start()
        capture.start()
    }

    /** [out] holds frameSamples * 2 interleaved samples. */
    override fun read(out: ShortArray): Long {
        val t = mic.read(left)
        capture.take(right)
        interleave(left, right, out)
        return t
    }

    override fun stop() {
        mic.stop()
        capture.stop()
    }
}

/** out = l0 r0 l1 r1 ... */
fun interleave(left: ShortArray, right: ShortArray, out: ShortArray) {
    for (i in left.indices) {
        out[2 * i] = left[i]
        out[2 * i + 1] = right[i]
    }
}
/**
 * Absorbs the burstiness of playback capture: output starts once a ~30 ms cushion is buffered
 * and, after an underrun, waits for the cushion again instead of emitting a gap every frame.
 * Latency is capped at three cushions (clock drift between capture and the consumer).
 */
class JitterBuffer(sampleRate: Int) {
    private val fifo = SampleFifo(sampleRate / 2)
    private val minCushion = sampleRate * 30 / 1000
    private var priming = true

    fun push(src: ShortArray, n: Int) = fifo.push(src, n)

    fun take(out: ShortArray) {
        val cushion = maxOf(minCushion, out.size * 2)
        if (priming && fifo.size >= cushion) priming = false
        if (priming) {
            out.fill(0)
            return
        }
        fifo.dropOldestAbove(cushion * 3)
        if (fifo.size < out.size) priming = true  // underrun: rebuild the cushion before resuming
        fifo.pop(out)
    }
}

/** Single-thread sample FIFO. */
class SampleFifo(capacity: Int) {
    private val buf = ShortArray(capacity)
    private var start = 0
    var size = 0
        private set

    fun push(src: ShortArray, n: Int) {
        for (i in 0 until n) {
            if (size == buf.size) { start = (start + 1) % buf.size; size-- }  // full: drop oldest
            buf[(start + size) % buf.size] = src[i]
            size++
        }
    }

    fun dropOldestAbove(limit: Int) {
        if (size > limit) { start = (start + size - limit) % buf.size; size = limit }
    }

    /** Pops out.size samples; pads with zeros when the FIFO runs short. */
    fun pop(out: ShortArray) {
        val n = minOf(size, out.size)
        for (i in 0 until n) out[i] = buf[(start + i) % buf.size]
        out.fill(0, n, out.size)
        start = (start + n) % buf.size
        size -= n
    }
}
