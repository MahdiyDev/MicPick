package dev.micpick.audio

/** The user's send volume, in percent (100 = unchanged), applied to each captured frame on the phone. */
object Volume {
    const val MAX = 200
    const val STEP = 5

    /** Mono: the volume of the part being sent. Stereo (mic + phone audio): left = mic, right = phone audio. */
    fun apply(buf: ShortArray, channels: Int, mode: InputMode, micPercent: Int, devicePercent: Int) {
        if (channels == 2) {
            scale(buf, 0, 2, micPercent)
            scale(buf, 1, 2, devicePercent)
        } else {
            scale(buf, 0, 1, if (mode == InputMode.DEVICE) devicePercent else micPercent)
        }
    }

    private fun scale(buf: ShortArray, start: Int, step: Int, percent: Int) {
        if (percent == 100) return
        val g = percent / 100f
        var i = start
        while (i < buf.size) {
            buf[i] = (buf[i] * g).toInt().coerceIn(-32768, 32767).toShort()
            i += step
        }
    }
}