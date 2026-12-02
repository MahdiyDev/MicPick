// MicPick wire protocol v1 — Kotlin implementation.
// Normative spec: protocol/PROTOCOL.md. Must stay byte-compatible with the C++ implementation
// (windows/src/protocol) and the vectors in protocol/test-vectors.
//
// Unsigned mapping: u8/u16 -> Int, u32 -> Long (0..2^32-1), u64 -> Long (raw 64 bits).
package dev.micpick.protocol

import java.nio.BufferUnderflowException
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.UUID
import java.util.zip.CRC32

object Proto {
    const val MAGIC0: Int = 0x4D
    const val MAGIC1: Int = 0x50
    const val VERSION: Int = 1
    const val HEADER_SIZE = 6
    const val CRC_SIZE = 4
    const val FRAME_OVERHEAD = HEADER_SIZE + CRC_SIZE
    const val MAX_PAYLOAD = 4096
    const val MAX_FRAME = MAX_PAYLOAD + FRAME_OVERHEAD
    const val AUDIO_HEADER_SIZE = 16

    val SERVICE_UUID: UUID = UUID.fromString("6d696370-6963-4b70-9c6b-1e2f7a4d8b53")

    const val CODEC_PCM16 = 0
    const val CODEC_OPUS = 1
    const val CODEC_MASK_PCM16 = 1L shl 0
    const val CODEC_MASK_OPUS = 1L shl 1

    val RATE_TABLE = intArrayOf(16000, 24000, 44100, 48000)

    fun rateToMaskBit(rate: Int): Long {
        val i = RATE_TABLE.indexOf(rate)
        return if (i < 0) 0 else 1L shl i
    }

    fun ratesFromMask(mask: Long): List<Int> =
        RATE_TABLE.filterIndexed { i, _ -> mask and (1L shl i) != 0L }
}

object MsgType {
    const val HELLO = 0x01
    const val HELLO_ACK = 0x02
    const val STREAM_START = 0x03
    const val STREAM_START_ACK = 0x04
    const val STREAM_STOP = 0x05
    const val CONTROL = 0x06
    const val AUDIO = 0x10
    const val PING = 0x20
    const val PONG = 0x21
    const val STATS = 0x30
    const val BYE = 0x7E
    const val ERROR = 0x7F
}

object Status {
    const val OK = 0
    const val VERSION_UNSUPPORTED = 1
    const val BUSY = 2
    const val FORMAT_UNSUPPORTED = 3
    const val BAD_STATE = 4
    const val MALFORMED = 5

    fun name(code: Int): String = when (code) {
        OK -> "OK"
        VERSION_UNSUPPORTED -> "protocol version not supported"
        BUSY -> "PC is busy with another phone"
        FORMAT_UNSUPPORTED -> "audio format not supported by PC"
        BAD_STATE -> "bad state"
        MALFORMED -> "malformed message"
        else -> "status $code"
    }
}

object ControlCommand {
    const val START_MIC = 1
    const val STOP_MIC = 2
    const val SET_PROFILE = 3
}

sealed interface Message {
    val type: Int
}

data class Hello(
    val sessionId: Long, val codecMask: Long, val rateMask: Long,
    val deviceName: String, val appVersion: String,
) : Message { override val type get() = MsgType.HELLO }

data class HelloAck(
    val status: Int, val codecMask: Long, val rateMask: Long,
    val serverName: String, val appVersion: String,
) : Message { override val type get() = MsgType.HELLO_ACK }

data class StreamStart(
    val streamId: Int, val codec: Int, val channels: Int, val sampleRate: Long,
    val frameSamples: Int, val bitrate: Long, val profile: Int, val source: Int,
) : Message { override val type get() = MsgType.STREAM_START }

data class StreamStartAck(val streamId: Int, val status: Int) : Message {
    override val type get() = MsgType.STREAM_START_ACK
}

data class StreamStop(val streamId: Int, val reason: Int) : Message {
    override val type get() = MsgType.STREAM_STOP
}

data class Control(val command: Int, val arg: Int) : Message {
    override val type get() = MsgType.CONTROL
}

class Audio(
    val streamId: Int, val seq: Long, val captureTimeNs: Long, val sampleCount: Int,
    val data: ByteArray,
) : Message {
    override val type get() = MsgType.AUDIO
    override fun equals(other: Any?): Boolean =
        other is Audio && streamId == other.streamId && seq == other.seq &&
            captureTimeNs == other.captureTimeNs && sampleCount == other.sampleCount &&
            data.contentEquals(other.data)
    override fun hashCode(): Int = (streamId * 31 + seq.hashCode()) * 31 + data.contentHashCode()
    override fun toString() = "Audio(stream=$streamId, seq=$seq, t=$captureTimeNs, n=$sampleCount, ${data.size} B)"
}

data class Ping(val pingId: Long, val t1: Long) : Message { override val type get() = MsgType.PING }

data class Pong(val pingId: Long, val t1: Long, val t2: Long, val t3: Long) : Message {
    override val type get() = MsgType.PONG
}

data class Stats(
    val streamId: Int, val packetsReceived: Long, val packetsLost: Long, val bytesPerSec: Long,
    val latencyUs: Int, val rttUs: Long, val bufferMs: Int,
) : Message { override val type get() = MsgType.STATS }

data class Bye(val reason: Int) : Message { override val type get() = MsgType.BYE }

data class ErrorMsg(val code: Int, val message: String) : Message { override val type get() = MsgType.ERROR }

class RawFrame(val version: Int, val type: Int, val payload: ByteArray)

sealed interface DecodeResult {
    data class Ok(val message: Message) : DecodeResult
    data object UnknownType : DecodeResult
    data object Malformed : DecodeResult
}

object Codec {
    fun crc32(data: ByteArray, off: Int = 0, len: Int = data.size): Long {
        val c = CRC32() // CRC-32/ISO-HDLC, identical to the spec
        c.update(data, off, len)
        return c.value
    }

    /** Encodes a complete frame. Throws IllegalArgumentException if the payload exceeds 4096 bytes. */
    fun encode(m: Message): ByteArray {
        val payload = encodePayload(m)
        require(payload.size <= Proto.MAX_PAYLOAD) { "payload too large: ${payload.size}" }
        val out = ByteBuffer.allocate(payload.size + Proto.FRAME_OVERHEAD).order(ByteOrder.LITTLE_ENDIAN)
        out.put(Proto.MAGIC0.toByte()).put(Proto.MAGIC1.toByte()).put(Proto.VERSION.toByte()).put(m.type.toByte())
        out.putShort(payload.size.toShort())
        out.put(payload)
        val arr = out.array()
        out.putInt(crc32(arr, 0, Proto.HEADER_SIZE + payload.size).toInt())
        return arr
    }

    private fun encodePayload(m: Message): ByteArray {
        val w = Writer()
        when (m) {
            is Hello -> { w.u64(m.sessionId); w.u32(m.codecMask); w.u32(m.rateMask); w.str(m.deviceName); w.str(m.appVersion) }
            is HelloAck -> { w.u8(m.status); w.u32(m.codecMask); w.u32(m.rateMask); w.str(m.serverName); w.str(m.appVersion) }
            is StreamStart -> {
                w.u16(m.streamId); w.u8(m.codec); w.u8(m.channels); w.u32(m.sampleRate)
                w.u16(m.frameSamples); w.u32(m.bitrate); w.u8(m.profile); w.u8(m.source)
            }
            is StreamStartAck -> { w.u16(m.streamId); w.u8(m.status) }
            is StreamStop -> { w.u16(m.streamId); w.u8(m.reason) }
            is Control -> { w.u8(m.command); w.u8(m.arg) }
            is Audio -> { w.u16(m.streamId); w.u32(m.seq); w.u64(m.captureTimeNs); w.u16(m.sampleCount); w.bytes(m.data) }
            is Ping -> { w.u32(m.pingId); w.u64(m.t1) }
            is Pong -> { w.u32(m.pingId); w.u64(m.t1); w.u64(m.t2); w.u64(m.t3) }
            is Stats -> {
                w.u16(m.streamId); w.u32(m.packetsReceived); w.u32(m.packetsLost); w.u32(m.bytesPerSec)
                w.i32(m.latencyUs); w.u32(m.rttUs); w.u16(m.bufferMs)
            }
            is Bye -> w.u8(m.reason)
            is ErrorMsg -> { w.u16(m.code); w.str(m.message) }
        }
        return w.toByteArray()
    }

    fun decodePayload(type: Int, p: ByteArray): DecodeResult {
        val r = ByteBuffer.wrap(p).order(ByteOrder.LITTLE_ENDIAN)
        return try {
            val m: Message = when (type) {
                MsgType.HELLO -> Hello(r.u64(), r.u32(), r.u32(), r.str(), r.str())
                MsgType.HELLO_ACK -> HelloAck(r.u8(), r.u32(), r.u32(), r.str(), r.str())
                MsgType.STREAM_START -> StreamStart(r.u16(), r.u8(), r.u8(), r.u32(), r.u16(), r.u32(), r.u8(), r.u8())
                MsgType.STREAM_START_ACK -> StreamStartAck(r.u16(), r.u8())
                MsgType.STREAM_STOP -> StreamStop(r.u16(), r.u8())
                MsgType.CONTROL -> Control(r.u8(), r.u8())
                MsgType.AUDIO -> {
                    val id = r.u16(); val seq = r.u32(); val t = r.u64(); val n = r.u16()
                    val data = ByteArray(r.remaining()).also { r.get(it) }
                    Audio(id, seq, t, n, data)
                }
                MsgType.PING -> Ping(r.u32(), r.u64())
                MsgType.PONG -> Pong(r.u32(), r.u64(), r.u64(), r.u64())
                MsgType.STATS -> Stats(r.u16(), r.u32(), r.u32(), r.u32(), r.int, r.u32(), r.u16())
                MsgType.BYE -> Bye(r.u8())
                MsgType.ERROR -> ErrorMsg(r.u16(), r.str())
                else -> return DecodeResult.UnknownType
            }
            DecodeResult.Ok(m)
        } catch (_: BufferUnderflowException) {
            DecodeResult.Malformed
        }
    }

    private fun ByteBuffer.u8(): Int = get().toInt() and 0xFF
    private fun ByteBuffer.u16(): Int = short.toInt() and 0xFFFF
    private fun ByteBuffer.u32(): Long = int.toLong() and 0xFFFFFFFFL
    private fun ByteBuffer.u64(): Long = long
    private fun ByteBuffer.str(): String {
        val n = u8()
        if (remaining() < n) throw BufferUnderflowException()
        val b = ByteArray(n); get(b)
        return String(b, Charsets.UTF_8)
    }

    private class Writer {
        private var buf = ByteArray(64)
        private var n = 0
        private fun ensure(k: Int) { if (n + k > buf.size) buf = buf.copyOf(maxOf(buf.size * 2, n + k)) }
        fun u8(v: Int) { ensure(1); buf[n++] = v.toByte() }
        fun u16(v: Int) { u8(v); u8(v ushr 8) }
        fun u32(v: Long) { for (i in 0 until 4) u8((v ushr (8 * i)).toInt()) }
        fun i32(v: Int) = u32(v.toLong())
        fun u64(v: Long) { for (i in 0 until 8) u8((v ushr (8 * i)).toInt()) }
        fun bytes(b: ByteArray) { ensure(b.size); System.arraycopy(b, 0, buf, n, b.size); n += b.size }
        fun str(s: String) {
            val b = s.toByteArray(Charsets.UTF_8)
            var len = minOf(b.size, 255)
            // Truncate on a UTF-8 code point boundary.
            while (len in 1 until b.size && (b[len].toInt() and 0xC0) == 0x80) len--
            u8(len); ensure(len); System.arraycopy(b, 0, buf, n, len); n += len
        }
        fun toByteArray(): ByteArray = buf.copyOf(n)
    }
}

/** Incremental stream parser implementing the receiver rules of PROTOCOL.md §2. */
class FrameReader {
    private var buf = ByteArray(16384)
    private var start = 0
    private var end = 0
    var skippedBytes = 0L; private set
    var crcErrors = 0L; private set

    val buffered: Int get() = end - start

    fun feed(src: ByteArray, off: Int = 0, len: Int = src.size) {
        if (start > 0 && (end + len > buf.size)) {
            System.arraycopy(buf, start, buf, 0, end - start)
            end -= start; start = 0
        }
        if (end + len > buf.size) buf = buf.copyOf(maxOf(buf.size * 2, end + len))
        System.arraycopy(src, off, buf, end, len)
        end += len
    }

    private fun b(i: Int) = buf[start + i].toInt() and 0xFF

    fun next(): RawFrame? {
        while (true) {
            while (buffered >= 2 && !(b(0) == Proto.MAGIC0 && b(1) == Proto.MAGIC1)) { start++; skippedBytes++ }
            if (buffered < Proto.HEADER_SIZE) return null
            val len = b(4) or (b(5) shl 8)
            if (len > Proto.MAX_PAYLOAD) { start++; skippedBytes++; continue }
            val total = Proto.HEADER_SIZE + len + Proto.CRC_SIZE
            if (buffered < total) return null
            val c = Proto.HEADER_SIZE + len
            val want = (b(c).toLong() or (b(c + 1).toLong() shl 8) or (b(c + 2).toLong() shl 16) or (b(c + 3).toLong() shl 24))
            if (Codec.crc32(buf, start, Proto.HEADER_SIZE + len) != want) {
                crcErrors++; start++; skippedBytes++; continue
            }
            val f = RawFrame(b(2), b(3), buf.copyOfRange(start + Proto.HEADER_SIZE, start + Proto.HEADER_SIZE + len))
            start += total
            if (start == end) { start = 0; end = 0 }
            return f
        }
    }
}
