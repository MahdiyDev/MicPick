package dev.micpick.audio

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Test

class SampleFifoTest {
    private fun s(vararg v: Int) = ShortArray(v.size) { v[it].toShort() }

    @Test
    fun popPadsWithZerosOnUnderrun() {
        val f = SampleFifo(8)
        f.push(s(1, 2, 3), 3)
        val out = ShortArray(5)
        f.pop(out)
        assertArrayEquals(s(1, 2, 3, 0, 0), out)
        assertEquals(0, f.size)
    }

    @Test
    fun fullFifoDropsOldestAndWrapsAround() {
        val f = SampleFifo(4)
        f.push(s(1, 2, 3, 4, 5, 6), 6)  // keeps 3,4,5,6
        val out = ShortArray(2)
        f.pop(out)
        assertArrayEquals(s(3, 4), out)
        f.push(s(7, 8), 2)              // wraps
        val rest = ShortArray(4)
        f.pop(rest)
        assertArrayEquals(s(5, 6, 7, 8), rest)
    }

    @Test
    fun dropOldestAboveBoundsLatency() {
        val f = SampleFifo(10)
        f.push(s(1, 2, 3, 4, 5, 6, 7), 7)
        f.dropOldestAbove(3)
        val out = ShortArray(3)
        f.pop(out)
        assertArrayEquals(s(5, 6, 7), out)
    }
}
