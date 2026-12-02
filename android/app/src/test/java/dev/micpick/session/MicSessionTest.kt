package dev.micpick.session

import dev.micpick.audio.InputMode
import dev.micpick.audio.PcmSource
import dev.micpick.audio.Profile
import dev.micpick.protocol.Audio
import dev.micpick.protocol.Codec
import dev.micpick.protocol.Control
import dev.micpick.protocol.ControlCommand
import dev.micpick.protocol.DecodeResult
import dev.micpick.protocol.FrameReader
import dev.micpick.protocol.Hello
import dev.micpick.protocol.HelloAck
import dev.micpick.protocol.Message
import dev.micpick.protocol.Ping
import dev.micpick.protocol.Pong
import dev.micpick.protocol.Status
import dev.micpick.protocol.StreamStart
import dev.micpick.protocol.StreamStartAck
import dev.micpick.protocol.StreamStop
import dev.micpick.transport.Connector
import dev.micpick.transport.Link
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit

/** End-to-end session tests against a simulated PC over in-memory links (no Android needed). */
class MicSessionTest {

    // ---- in-memory byte pipe ------------------------------------------------------------
    private class Pipe {
        private val q = LinkedBlockingQueue<ByteArray>()
        @Volatile var closed = false
        @Volatile var blocked = false
        private var cur: ByteArray? = null
        private var pos = 0
        private val EOF = ByteArray(0)

        val input = object : InputStream() {
            override fun read(): Int {
                val b = ByteArray(1)
                return if (read(b, 0, 1) < 0) -1 else b[0].toInt() and 0xFF
            }
            override fun read(b: ByteArray, off: Int, len: Int): Int {
                while (cur == null || pos >= cur!!.size) {
                    if (closed && q.isEmpty()) throw IOException("closed")
                    val n = q.poll(20, TimeUnit.MILLISECONDS) ?: continue
                    if (n === EOF) throw IOException("closed")
                    cur = n; pos = 0
                }
                val k = minOf(len, cur!!.size - pos)
                System.arraycopy(cur!!, pos, b, off, k)
                pos += k
                return k
            }
        }
        val output = object : OutputStream() {
            override fun write(b: Int) = write(byteArrayOf(b.toByte()), 0, 1)
            override fun write(b: ByteArray, off: Int, len: Int) {
                while (blocked && !closed) Thread.sleep(5)
                if (closed) throw IOException("closed")
                q.put(b.copyOfRange(off, off + len))
            }
        }
        fun close() { closed = true; q.put(EOF) }
    }

    /** Simulated Windows receiver for one connection. */
    private class FakePc(val helloStatus: Int = Status.OK, val answerPings: Boolean = true) {
        val toPhone = Pipe()
        val toPc = Pipe()
        val received = LinkedBlockingQueue<Message>()
        @Volatile var running = true
        val link = object : Link {
            override val input get() = toPhone.input
            override val output get() = toPc.output
            override val peerName = "FakePC"
            override fun close() { toPhone.close(); toPc.close() }
        }
        private val thread = Thread {
            val r = FrameReader()
            val buf = ByteArray(4096)
            try {
                while (running) {
                    val n = toPc.input.read(buf, 0, buf.size)
                    r.feed(buf, 0, n)
                    while (true) {
                        val f = r.next() ?: break
                        val m = (Codec.decodePayload(f.type, f.payload) as? DecodeResult.Ok)?.message ?: continue
                        when (m) {
                            is Hello -> send(HelloAck(helloStatus, 1, 0xF, "FakePC", "test"))
                            is StreamStart -> send(StreamStartAck(m.streamId, Status.OK))
                            is Ping -> if (answerPings) send(Pong(m.pingId, m.t1, System.nanoTime(), System.nanoTime()))
                            else -> {}
                        }
                        received.put(m)
                    }
                }
            } catch (_: IOException) {}
        }.apply { isDaemon = true; start() }

        fun send(m: Message) = try { toPhone.output.write(Codec.encode(m)) } catch (_: IOException) {}
        fun drop() { running = false; link.close() } // simulates the Bluetooth link breaking

        inline fun <reified T : Message> expect(timeoutMs: Long = 3000, pred: (T) -> Boolean = { true }): T {
            val deadline = System.currentTimeMillis() + timeoutMs
            while (System.currentTimeMillis() < deadline) {
                val m = received.poll(20, TimeUnit.MILLISECONDS) ?: continue
                if (m is T && pred(m)) return m
            }
            fail("PC did not receive ${T::class.simpleName}")
            throw AssertionError()
        }
    }

    private class FakeConnector(vararg pcs: FakePc) : Connector {
        val pcs = LinkedBlockingQueue(pcs.toList())
        var attempts = 0
        override val targetName = "FakePC"
        override fun connect(): Link {
            attempts++
            val pc = pcs.poll(50, TimeUnit.MILLISECONDS) ?: throw IOException("unreachable")
            return pc.link
        }
        override fun cancel() {}
    }

    /** 10 ms frames of a ramp, paced in real time. */
    private class FakeSource(val frameSamples: Int) : PcmSource {
        var t0 = 0L
        var frames = 0L
        override fun start() { t0 = System.nanoTime() }
        override fun read(out: ShortArray): Long {
            Thread.sleep(10)
            for (i in out.indices) out[i] = ((frames + i) % 1000).toShort()
            val t = t0 + frames * 10_000_000L / frameSamples
            frames += out.size
            return t
        }
        override fun stop() {}
    }

    private var settings = StreamSettings(profile = Profile.BALANCED, synthetic = false)
    private val session = MicSession(
        SessionDeps(
            deviceName = "TestPhone",
            appVersion = "test",
            phoneRateMask = { 0xF },
            settings = { settings },
            canRecord = { true },
            sourceFactory = { fmt, _ -> FakeSource(fmt.frameSamples) },
        ),
        Timing(pingIntervalMs = 100, peerTimeoutMs = 600, backoffMs = listOf(50, 100)),
    )

    @After
    fun tearDown() = session.disconnect()

    private fun waitFor(timeoutMs: Long = 3000, cond: (SessionState) -> Boolean): SessionState {
        val deadline = System.currentTimeMillis() + timeoutMs
        while (System.currentTimeMillis() < deadline) {
            val s = session.state.value
            if (cond(s)) return s
            Thread.sleep(10)
        }
        fail("timeout; state=${session.state.value}")
        throw AssertionError()
    }

    @Test
    fun handshakeAndStreamingWithContiguousSequence() {
        val pc = FakePc()
        session.setMicEnabled(true)
        session.connect(FakeConnector(pc))
        val hello = pc.expect<Hello>()
        assertEquals("TestPhone", hello.deviceName)
        val start = pc.expect<StreamStart>()
        assertEquals(24000L, start.sampleRate) // Balanced profile
        assertEquals(240, start.frameSamples)
        val seqs = (0 until 10).map { pc.expect<Audio>().seq }
        assertEquals((0L until 10L).toList(), seqs)
        val a = pc.expect<Audio>()
        assertEquals(480, a.data.size)
        assertEquals(start.streamId, a.streamId)
        waitFor { it.link == LinkState.STREAMING && it.rttMs != null }
    }

    @Test
    fun reconnectsAfterLinkDropWithSameSessionAndNewStream() {
        val pc1 = FakePc()
        val pc2 = FakePc()
        session.setMicEnabled(true)
        session.connect(FakeConnector(pc1, pc2))
        val hello1 = pc1.expect<Hello>()
        val start1 = pc1.expect<StreamStart>()
        pc1.expect<Audio> { it.seq >= 5 }

        pc1.drop()
        waitFor { it.link == LinkState.RECONNECT_WAIT || it.link == LinkState.CONNECTING }

        val hello2 = pc2.expect<Hello>()
        assertEquals("session id reused on reconnect", hello1.sessionId, hello2.sessionId)
        val start2 = pc2.expect<StreamStart>()
        assertTrue(start2.streamId != start1.streamId)
        assertEquals(0L, pc2.expect<Audio>().seq)
        waitFor { it.link == LinkState.STREAMING }
    }

    @Test
    fun heartbeatTimeoutTriggersReconnect() {
        val silent = FakePc(answerPings = false) // answers HELLO, then never sends anything again
        val healthy = FakePc()
        val c = FakeConnector(silent, healthy)
        session.connect(c)
        silent.expect<Hello>()
        waitFor { it.link == LinkState.READY }
        // No frames from the PC for > 600 ms -> phone gives up and reconnects to the next PC.
        healthy.expect<Hello>(timeoutMs = 3000)
        waitFor { it.link == LinkState.READY }
    }

    @Test
    fun switchingInputWhileLiveRestartsWithNewSource() {
        val pc = FakePc()
        session.setMicEnabled(true)
        session.connect(FakeConnector(pc))
        val first = pc.expect<StreamStart>()
        assertEquals(0, first.source)
        pc.expect<Audio>()
        settings = settings.copy(inputMode = InputMode.DEVICE)
        session.settingsChanged()
        pc.expect<StreamStop> { it.streamId == first.streamId }
        val second = pc.expect<StreamStart>()
        assertEquals(2, second.source)
        assertTrue(second.streamId != first.streamId)
    }

    @Test
    fun pcCanRemotelyStartAndStopTheMic() {
        val pc = FakePc()
        session.connect(FakeConnector(pc))
        pc.expect<Hello>()
        waitFor { it.link == LinkState.READY }
        pc.send(Control(ControlCommand.START_MIC, 0))
        pc.expect<StreamStart>()
        pc.expect<Audio>()
        pc.send(Control(ControlCommand.STOP_MIC, 0))
        pc.expect<StreamStop>()
        waitFor { it.link == LinkState.READY && !it.micWanted }
    }

    @Test
    fun busyRetriesAndVersionMismatchIsFatal() {
        val busy = FakePc(helloStatus = Status.BUSY)
        val ok = FakePc()
        session.connect(FakeConnector(busy, ok))
        busy.expect<Hello>()
        ok.expect<Hello>()
        waitFor { it.link == LinkState.READY }
        session.disconnect()
        waitFor { it.link == LinkState.IDLE }

        val incompatible = FakePc(helloStatus = Status.VERSION_UNSUPPORTED)
        val conn = FakeConnector(incompatible, FakePc())
        session.connect(conn)
        incompatible.expect<Hello>()
        val s = waitFor { it.link == LinkState.IDLE }
        assertNotNull(s.lastError)
        Thread.sleep(300)
        assertEquals("no reconnect after fatal error", 1, conn.attempts)
    }

    /** Regression: a SecurityException on the link thread (e.g. a Bluetooth call needing a
     *  permission the app lacks) used to escape the thread and crash the whole app on Connect. */
    @Test
    fun securityExceptionDuringConnectIsReportedNotFatalToApp() {
        val uncaught = java.util.concurrent.atomic.AtomicReference<Throwable?>(null)
        val prev = Thread.getDefaultUncaughtExceptionHandler()
        Thread.setDefaultUncaughtExceptionHandler { _, e -> uncaught.set(e) }
        try {
            var attempts = 0
            val throwing = object : Connector {
                override val targetName = "PC"
                override fun connect(): Link {
                    attempts++
                    throw SecurityException("Need android.permission.BLUETOOTH_SCAN")
                }
                override fun cancel() {}
            }
            session.connect(throwing)
            val s = waitFor { it.link == LinkState.IDLE && it.lastError != null }
            assertTrue(s.lastError!!.contains("permission"))
            Thread.sleep(300)
            assertEquals("no retry loop on permission errors", 1, attempts)
            assertEquals(null, uncaught.get())
        } finally {
            Thread.setDefaultUncaughtExceptionHandler(prev)
        }
    }

    @Test
    fun unexpectedRuntimeExceptionRetriesInsteadOfCrashing() {
        var attempts = 0
        val pc = FakePc()
        val flaky = object : Connector {
            override val targetName = "PC"
            override fun connect(): Link {
                attempts++
                if (attempts == 1) throw IllegalStateException("vendor stack glitch")
                return pc.link
            }
            override fun cancel() {}
        }
        session.connect(flaky)
        pc.expect<Hello>()
        waitFor { it.link == LinkState.READY }
        assertEquals(2, attempts)
    }

    @Test
    fun sendQueueDropsOldestUnderBackpressureWithoutDisconnecting() {
        val pc = FakePc()
        session.setMicEnabled(true)
        session.connect(FakeConnector(pc))
        pc.expect<Audio>()
        // Simulate full Bluetooth buffers: the phone's socket writes now block indefinitely.
        pc.toPc.blocked = true
        // The PC keeps talking, so the phone's heartbeat stays satisfied.
        val pinger = Thread {
            var id = 1000L
            while (pc.running) { pc.send(Ping(id++, System.nanoTime())); Thread.sleep(100) }
        }.apply { isDaemon = true; start() }
        val s = waitFor(5000) { it.packetsDropped > 0 }
        assertEquals(LinkState.STREAMING, s.link)
        // Queue is bounded at 200 ms of audio (Timing.maxQueueMs), so latency cannot grow without bound.
        assertTrue("queue ${s.queueMs} ms", s.queueMs <= 210)
        pc.drop()
        pinger.join(500)
    }
}