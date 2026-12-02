package dev.micpick.audio

import org.junit.Assert.assertArrayEquals
import org.junit.Test

class VolumeTest {
    private fun s(vararg v: Int) = ShortArray(v.size) { v[it].toShort() }

    @Test
    fun stereoScalesMicLeftAndPhoneAudioRightSeparately() {
        val buf = s(1000, 1000, -1000, -1000)
        Volume.apply(buf, 2, InputMode.BOTH, micPercent = 50, devicePercent = 150)
        assertArrayEquals(s(500, 1500, -500, -1500), buf)
    }

    @Test
    fun monoUsesTheVolumeOfThePartBeingSent() {
        val mic = s(1000)
        Volume.apply(mic, 1, InputMode.MIC, micPercent = 0, devicePercent = 200)
        assertArrayEquals(s(0), mic)
        val dev = s(1000)
        Volume.apply(dev, 1, InputMode.DEVICE, micPercent = 0, devicePercent = 200)
        assertArrayEquals(s(2000), dev)
    }

    @Test
    fun boostSaturatesInsteadOfWrapping() {
        val buf = s(30000, -30000)
        Volume.apply(buf, 1, InputMode.MIC, micPercent = 200, devicePercent = 100)
        assertArrayEquals(s(32767, -32768), buf)
    }
}