package dev.micpick.audio

import android.media.AudioFormat
import android.media.AudioRecord
import android.media.MediaRecorder
import dev.micpick.protocol.Proto

/** Quality profiles (PROTOCOL.md §8). Ids are sent on the wire. */
enum class Profile(val id: Int, val label: String, val preferredRate: Int, val frameMs: Int) {
    LOW_LATENCY(0, "Low latency", 24000, 5),
    BALANCED(1, "Balanced", 24000, 10),
    HIGH_QUALITY(2, "High quality", 48000, 10);

    companion object {
        fun fromId(id: Int): Profile = entries.firstOrNull { it.id == id } ?: BALANCED
    }
}

/**
 * Android capture sources. VOICE_RECOGNITION is the default: the Android CDD requires it to have a
 * flat frequency response (±3 dB, 100 Hz–4 kHz) with AGC and noise suppression off. MIC has no such
 * requirement, and a Galaxy S25 recording made with MIC measured strongly muffled and boomy
 * (2-3 kHz ~25 dB below normal speech balance).
 */
enum class MicSource(val androidSource: Int, val label: String) {
    VOICE_RECOGNITION(MediaRecorder.AudioSource.VOICE_RECOGNITION, "Natural voice (recommended)"),
    MIC(MediaRecorder.AudioSource.MIC, "Phone default (vendor processing)"),
    VOICE_COMMUNICATION(MediaRecorder.AudioSource.VOICE_COMMUNICATION, "Voice call (echo cancel + noise suppression)"),
    UNPROCESSED(MediaRecorder.AudioSource.UNPROCESSED, "Unprocessed (raw)"),
    CAMCORDER(MediaRecorder.AudioSource.CAMCORDER, "Camcorder");
}

/**
 * What the phone sends. [wireSource] is STREAM_START.source in the protocol.
 * DEVICE/BOTH use Android's playback capture (Android 10+, needs MediaProjection consent).
 * BOTH is stereo (left = microphone, right = phone audio) so the PC can listen to either part.
 */
enum class InputMode(val wireSource: Int) {
    MIC(0),
    DEVICE(2),
    BOTH(3);
}

/** The concrete format of one stream. */
data class StreamFormat(
    val sampleRate: Int,
    val frameSamples: Int,
    val profile: Profile,
    val synthetic: Boolean,
    val channels: Int = 1,
) {
    val frameMs: Double get() = frameSamples * 1000.0 / sampleRate
    val payloadBitrate: Int get() = sampleRate * 16 * channels
    /** Wire bitrate including frame + AUDIO header overhead. */
    val wireBitrate: Int get() =
        ((frameSamples * 2 * channels + Proto.FRAME_OVERHEAD + Proto.AUDIO_HEADER_SIZE) * 8.0 * sampleRate / frameSamples).toInt()
}

object FormatSelector {
    /** Bit mask (protocol rate_mask) of the rates the device's AudioRecord accepts for mono PCM16. */
    fun phoneRateMask(): Long {
        var mask = 0L
        for (rate in Proto.RATE_TABLE) {
            val min = AudioRecord.getMinBufferSize(rate, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT)
            if (min > 0) mask = mask or Proto.rateToMaskBit(rate)
        }
        return mask
    }

    /**
     * PROTOCOL.md §8: highest common rate <= preferred, otherwise lowest common rate above it.
     * Returns null if there is no common rate.
     */
    fun chooseRate(preferred: Int, commonMask: Long): Int? {
        val common = Proto.ratesFromMask(commonMask)
        return common.filter { it <= preferred }.maxOrNull() ?: common.filter { it > preferred }.minOrNull()
    }

    /**
     * Bluetooth RFCOMM carried at most ~790 kbit/s in our measurements; 24 kHz stereo PCM needs ~800,
     * so stereo is capped at 16 kHz (~530 kbit/s).
     */
    const val MAX_STEREO_RATE = 16000

    fun select(
        profile: Profile, rateOverride: Int?, phoneMask: Long, pcMask: Long, synthetic: Boolean, stereo: Boolean = false,
    ): StreamFormat? {
        var preferred = rateOverride ?: profile.preferredRate
        if (stereo) preferred = minOf(preferred, MAX_STEREO_RATE)
        val rate = chooseRate(preferred, phoneMask and pcMask) ?: return null
        if (stereo && rate > MAX_STEREO_RATE) return null
        return StreamFormat(rate, rate * profile.frameMs / 1000, profile, synthetic, if (stereo) 2 else 1)
    }
}
