package dev.micpick.session

import dev.micpick.audio.FormatSelector
import dev.micpick.audio.Profile
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class OutboundQueueTest {
    private fun b(v: Int) = byteArrayOf(v.toByte())

    @Test
    fun controlHasPriorityAndAudioDropsOldest() {
        val q = OutboundQueue(3)
        for (i in 1..5) q.offerAudio(b(i)) // 1 and 2 dropped (overflow)
        q.offerControl(b(100))
        assertEquals(2L, q.droppedAudio)
        assertArrayEquals(b(100), q.take(10))
        assertArrayEquals(b(3), q.take(10))
        assertArrayEquals(b(4), q.take(10))
        assertArrayEquals(b(5), q.take(10))
        assertNull(q.take(20)) // underflow: times out
    }

    @Test
    fun closeDrainsRemainingThenReturnsNull() {
        val q = OutboundQueue(4)
        q.offerControl(b(1))
        q.close()
        assertArrayEquals(b(1), q.take(10))
        assertNull(q.take(1000))
        assertEquals(false, q.offerControl(b(2)))
    }
}

class FormatSelectorTest {
    @Test
    fun rateChoiceFollowsSpec() {
        // 16k + 48k common, prefer 24k -> highest <= 24k = 16k
        assertEquals(16000, FormatSelector.chooseRate(24000, 0b1001))
        // only 44.1k + 48k, prefer 24k -> lowest above = 44.1k
        assertEquals(44100, FormatSelector.chooseRate(24000, 0b1100))
        assertEquals(null, FormatSelector.chooseRate(48000, 0))
    }

    @Test
    fun profileFormats() {
        val hq = FormatSelector.select(Profile.HIGH_QUALITY, null, 0xF, 0xF, false)!!
        assertEquals(48000, hq.sampleRate)
        assertEquals(480, hq.frameSamples)
        val ll = FormatSelector.select(Profile.LOW_LATENCY, null, 0xF, 0xF, false)!!
        assertEquals(24000, ll.sampleRate)
        assertEquals(120, ll.frameSamples)
        // Wire rate per ARCHITECTURE.md §3.3: (960 + 26) B * 100/s = 788.8 kbit/s
        assertEquals(788800, hq.wireBitrate)
        val o = FormatSelector.select(Profile.BALANCED, 16000, 0xF, 0xF, false)!!
        assertEquals(160, o.frameSamples)
    }
}
