package dev.micpick.audio

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.random.Random

class JitterBufferTest {
    /**
     * Capture delivers 20 ms bursts with ±4 ms jitter (as playback capture does); the consumer takes
     * 10 ms frames on a steady clock. Returns the number of output frames that contain a gap (zeros)
     * after the signal has started.
     */
    private fun gapsWith(take: (ShortArray) -> Unit, push: (ShortArray, Int) -> Unit): Int {
        val rate = 48000
        val rnd = Random(1)
        val burst = ShortArray(rate / 50) { 1000 }  // non-zero signal
        val out = ShortArray(rate / 100)
        val pushAt = (0 until 100).map { 9 + it * 20 + rnd.nextInt(-4, 5) }.toMutableList()
        var started = false
        var gaps = 0
        for (t in 0 until 1900) {
            while (pushAt.isNotEmpty() && pushAt.first() <= t) { pushAt.removeAt(0); push(burst, burst.size) }
            if (t % 10 == 0) {
                take(out)
                if (out.any { it != 0.toShort() }) started = true
                if (started && out.any { it == 0.toShort() }) gaps++
            }
        }
        return gaps
    }

    @Test
    fun cushionHidesCaptureJitter() {
        val jb = JitterBuffer(48000)
        assertEquals(0, gapsWith(jb::take, jb::push))
    }

    @Test
    fun withoutCushionTheSameScheduleHasGaps() {
        // Control: proves the schedule above really produces gaps with a plain FIFO (the old code).
        val f = SampleFifo(24000)
        assertTrue(gapsWith(f::pop, f::push) > 0)
    }

    @Test
    fun outputsSilenceUntilPrimed() {
        val jb = JitterBuffer(48000)
        jb.push(ShortArray(480) { 5 }, 480)  // 10 ms < 30 ms cushion
        val out = ShortArray(480) { 9 }
        jb.take(out)
        assertTrue(out.all { it == 0.toShort() })
    }
}
