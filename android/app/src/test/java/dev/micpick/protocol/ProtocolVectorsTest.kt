package dev.micpick.protocol

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

/** Byte-exact compatibility with protocol/test-vectors (shared with the C++ implementation). */
class ProtocolVectorsTest {
    private val dir = File(System.getProperty("micpick.vectors") ?: "../../protocol/test-vectors")

    private data class Vector(val name: String, val type: Int, val f: Map<String, String>)

    private fun load(): List<Vector> =
        File(dir, "vectors.txt").readText(Charsets.UTF_8).split('\n').filter { it.isNotEmpty() }.map { line ->
            val cols = line.split('\t')
            Vector(cols[0], cols[1].removePrefix("0x").toInt(16),
                cols.drop(2).associate { it.substringBefore('=') to it.substringAfter('=') })
        }

    private fun Vector.u(k: String): Long = f.getValue(k).toULong().toLong()
    private fun Vector.i(k: String): Int = f.getValue(k).toInt()
    private fun Vector.s(k: String): String = f.getValue(k)
    private fun Vector.hex(k: String): ByteArray =
        f.getValue(k).removePrefix("hex:").chunked(2).map { it.toInt(16).toByte() }.toByteArray()

    private fun build(v: Vector): Message = when (v.type) {
        MsgType.HELLO -> Hello(v.u("session_id"), v.u("codec_mask"), v.u("rate_mask"), v.s("device_name"), v.s("app_version"))
        MsgType.HELLO_ACK -> HelloAck(v.i("status"), v.u("codec_mask"), v.u("rate_mask"), v.s("server_name"), v.s("app_version"))
        MsgType.STREAM_START -> StreamStart(v.i("stream_id"), v.i("codec"), v.i("channels"), v.u("sample_rate"),
            v.i("frame_samples"), v.u("bitrate"), v.i("profile"), v.i("source"))
        MsgType.STREAM_START_ACK -> StreamStartAck(v.i("stream_id"), v.i("status"))
        MsgType.STREAM_STOP -> StreamStop(v.i("stream_id"), v.i("reason"))
        MsgType.CONTROL -> Control(v.i("command"), v.i("arg"))
        MsgType.AUDIO -> Audio(v.i("stream_id"), v.u("seq"), v.u("capture_time_ns"), v.i("sample_count"), v.hex("data"))
        MsgType.PING -> Ping(v.u("ping_id"), v.u("t1"))
        MsgType.PONG -> Pong(v.u("ping_id"), v.u("t1"), v.u("t2"), v.u("t3"))
        MsgType.STATS -> Stats(v.i("stream_id"), v.u("packets_received"), v.u("packets_lost"), v.u("bytes_per_sec"),
            v.i("latency_us"), v.u("rtt_us"), v.i("buffer_ms"))
        MsgType.BYE -> Bye(v.i("reason"))
        MsgType.ERROR -> ErrorMsg(v.i("code"), v.s("message"))
        else -> error("unknown type ${v.type}")
    }

    @Test
    fun crcCheckValue() {
        assertEquals(0xCBF43926L, Codec.crc32("123456789".toByteArray()))
    }

    @Test
    fun allVectorsEncodeByteExactAndDecode() {
        val vectors = load()
        assertTrue("expected >= 13 vectors in $dir", vectors.size >= 13)
        for (v in vectors) {
            val expected = File(dir, "${v.name}.bin").readBytes()
            val msg = build(v)
            assertArrayEquals("encode ${v.name}", expected, Codec.encode(msg))
            val r = FrameReader()
            r.feed(expected)
            val f = r.next()!!
            assertEquals(1, f.version)
            assertEquals(v.type, f.type)
            assertEquals("decode ${v.name}", DecodeResult.Ok(msg), Codec.decodePayload(f.type, f.payload))
            assertNull(r.next())
        }
    }

    @Test
    fun readerByteByByteAndResync() {
        val good1 = Codec.encode(Ping(1, 2))
        val bad = Codec.encode(Ping(9, 9)).also { it[8] = (it[8].toInt() xor 0xFF).toByte() }
        val good2 = Codec.encode(Bye(1))
        val stream = byteArrayOf(0, 0x4D, 0x13) + good1 + byteArrayOf(0x4D, 0x50, 1, 0x10, 0xFF.toByte(), 0xFF.toByte()) + bad + good2
        val r = FrameReader()
        val types = mutableListOf<Int>()
        for (b in stream) {
            r.feed(byteArrayOf(b))
            while (true) types += (r.next() ?: break).type
        }
        assertEquals(listOf(MsgType.PING, MsgType.BYE), types)
        assertTrue(r.crcErrors >= 1)
    }

    @Test
    fun malformedAndForwardCompatible() {
        assertEquals(DecodeResult.Malformed, Codec.decodePayload(MsgType.PING, byteArrayOf(1, 0, 0, 0, 5)))
        assertEquals(DecodeResult.Ok(Bye(2)), Codec.decodePayload(MsgType.BYE, byteArrayOf(2, 0xAA.toByte())))
        assertEquals(DecodeResult.UnknownType, Codec.decodePayload(0x55, ByteArray(0)))
    }

    @Test
    fun longStringTruncatedOnUtf8Boundary() {
        val name = "Ü".repeat(200) // 400 bytes
        val f = Codec.encode(Hello(1, 1, 1, name, ""))
        val r = FrameReader().apply { feed(f) }
        val raw = r.next()!!
        val h = (Codec.decodePayload(raw.type, raw.payload) as DecodeResult.Ok).message as Hello
        assertEquals(127, h.deviceName.length)
    }

    @Test(expected = IllegalArgumentException::class)
    fun oversizedPayloadRejected() {
        Codec.encode(Audio(1, 1, 1, 1, ByteArray(Proto.MAX_PAYLOAD - Proto.AUDIO_HEADER_SIZE + 1)))
    }
}
