package dev.micpick.audio

import kotlin.math.abs
import kotlin.math.log10
import kotlin.math.max
import kotlin.math.sqrt

object LevelMeter {
    const val FLOOR_DB = -90f

    /** Peak and RMS of a PCM16 buffer in dBFS. */
    fun measure(samples: ShortArray, count: Int = samples.size): Pair<Float, Float> {
        var peak = 0
        var sumSq = 0.0
        for (i in 0 until count) {
            val s = samples[i].toInt()
            peak = max(peak, abs(s))
            sumSq += s.toDouble() * s
        }
        val rms = if (count > 0) sqrt(sumSq / count) else 0.0
        return toDb(peak.toDouble()) to toDb(rms)
    }

    private fun toDb(v: Double): Float =
        if (v <= 0.0) FLOOR_DB else max(FLOOR_DB, (20 * log10(v / 32768.0)).toFloat())

    fun toBytesLe(samples: ShortArray, out: ByteArray) {
        for (i in samples.indices) {
            val s = samples[i].toInt()
            out[2 * i] = s.toByte()
            out[2 * i + 1] = (s shr 8).toByte()
        }
    }
}
