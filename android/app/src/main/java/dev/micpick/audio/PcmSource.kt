package dev.micpick.audio

import android.annotation.SuppressLint
import android.media.AudioFormat
import android.media.AudioRecord
import android.media.AudioTimestamp
import kotlin.math.PI
import kotlin.math.sin

/** A source of mono PCM16 frames, read in fixed-size packets on a dedicated thread. */
interface PcmSource {
    fun start()

    /**
     * Fills [out] completely (blocking) and returns the monotonic capture time (System.nanoTime base)
     * of the first sample, or 0 if unknown. Throws on failure.
     */
    fun read(out: ShortArray): Long

    fun stop()
}

class AudioCaptureException(msg: String) : Exception(msg)

/** Microphone capture via AudioRecord, with ADC timestamps from AudioRecord.getTimestamp(). */
class MicCapture(
    private val source: MicSource,
    private val sampleRate: Int,
    private val frameSamples: Int,
) : PcmSource {
    private var record: AudioRecord? = null
    private val ts = AudioTimestamp()
    private var framesRead = 0L

    @SuppressLint("MissingPermission") // caller checks RECORD_AUDIO before starting a stream
    override fun start() {
        val minBuf = AudioRecord.getMinBufferSize(sampleRate, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT)
        if (minBuf <= 0) throw AudioCaptureException("$sampleRate Hz is not supported by this device")
        // A few packets of headroom so a briefly descheduled thread does not overrun the HAL buffer.
        val bufBytes = maxOf(minBuf, frameSamples * 2 * 8)
        val r = AudioRecord(source.androidSource, sampleRate, AudioFormat.CHANNEL_IN_MONO,
            AudioFormat.ENCODING_PCM_16BIT, bufBytes)
        if (r.state != AudioRecord.STATE_INITIALIZED) {
            r.release()
            throw AudioCaptureException("Cannot open microphone (${source.label}, $sampleRate Hz)")
        }
        r.startRecording()
        if (r.recordingState != AudioRecord.RECORDSTATE_RECORDING) {
            r.release()
            throw AudioCaptureException("Microphone is in use by another app")
        }
        framesRead = 0
        record = r
    }

    override fun read(out: ShortArray): Long {
        val r = record ?: throw AudioCaptureException("not started")
        val firstFrame = framesRead
        var off = 0
        while (off < out.size) {
            val n = r.read(out, off, out.size - off, AudioRecord.READ_BLOCKING)
            if (n < 0) throw AudioCaptureException("AudioRecord.read failed: $n")
            off += n
        }
        framesRead += out.size
        // Capture time of firstFrame, extrapolated from the latest HAL timestamp (measured, not estimated).
        // getTimestamp fails until the first data has flowed; 0 marks "unknown" on the wire.
        if (r.getTimestamp(ts, AudioTimestamp.TIMEBASE_MONOTONIC) == AudioRecord.SUCCESS) {
            return ts.nanoTime + (firstFrame - ts.framePosition) * 1_000_000_000L / sampleRate
        }
        return 0L
    }

    override fun stop() {
        record?.let {
            try { it.stop() } catch (_: IllegalStateException) {}
            it.release()
        }
        record = null
    }
}

/**
 * Synthetic test signal (no microphone needed): a 440 Hz tone at -12 dBFS with a 1 kHz, -6 dBFS
 * beep for the first 50 ms of every second. Paced in real time by the monotonic clock.
 */
class SyntheticSource(private val sampleRate: Int) : PcmSource {
    private var startNs = 0L
    private var frameIndex = 0L
    private var phase440 = 0.0
    private var phase1k = 0.0

    override fun start() {
        startNs = System.nanoTime()
        frameIndex = 0
    }

    override fun read(out: ShortArray): Long {
        val first = frameIndex
        val captureNs = startNs + first * 1_000_000_000L / sampleRate
        // The packet is "complete" when its last sample would have been captured.
        val readyNs = startNs + (first + out.size) * 1_000_000_000L / sampleRate
        val waitNs = readyNs - System.nanoTime()
        if (waitNs > 0) Thread.sleep(waitNs / 1_000_000, (waitNs % 1_000_000).toInt())

        val d440 = 2 * PI * 440.0 / sampleRate
        val d1k = 2 * PI * 1000.0 / sampleRate
        val beepLen = sampleRate / 20
        for (i in out.indices) {
            val inBeep = ((first + i) % sampleRate) < beepLen
            val v = if (inBeep) 0.5 * sin(phase1k) else 0.25 * sin(phase440)
            out[i] = (v * 32767).toInt().toShort()
            phase440 += d440; if (phase440 > 2 * PI) phase440 -= 2 * PI
            phase1k += d1k; if (phase1k > 2 * PI) phase1k -= 2 * PI
        }
        frameIndex += out.size
        return captureNs
    }

    override fun stop() {}
}
