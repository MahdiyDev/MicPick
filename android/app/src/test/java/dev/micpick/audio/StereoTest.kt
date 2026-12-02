package dev.micpick.audio

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class StereoTest {
    @Test
    fun stereoIsCappedAt16kHzAndMonoIsNot() {
        val st = FormatSelector.select(Profile.HIGH_QUALITY, null, 0xF, 0xF, synthetic = false, stereo = true)!!
        assertEquals(16000, st.sampleRate)
        assertEquals(2, st.channels)
        assertEquals(16000 * 16 * 2, st.payloadBitrate)
        val mono = FormatSelector.select(Profile.HIGH_QUALITY, null, 0xF, 0xF, synthetic = false)!!
        assertEquals(48000, mono.sampleRate)
        assertEquals(1, mono.channels)
    }

    @Test
    fun stereoWithoutA16kHzOrLowerCommonRateIsRefused() {
        // Only 24 kHz in common (mask bit 1 per Proto.RATE_TABLE order 16/24/44.1/48).
        assertNull(FormatSelector.select(Profile.BALANCED, null, 0x2, 0x2, synthetic = false, stereo = true))
    }

    @Test
    fun interleaveLeftThenRight() {
        val out = ShortArray(6)
        interleave(shortArrayOf(1, 2, 3), shortArrayOf(10, 20, 30), out)
        assertArrayEquals(shortArrayOf(1, 10, 2, 20, 3, 30), out)
    }
}