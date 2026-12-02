package dev.micpick

import dev.micpick.audio.MicSource
import org.junit.Assert.assertEquals
import org.junit.Test

class SettingsMigrationTest {
    @Test
    fun v1MicOrMissingMovesToNaturalVoice() {
        assertEquals(MicSource.VOICE_RECOGNITION, resolveSource(MicSource.MIC, 1))
        assertEquals(MicSource.VOICE_RECOGNITION, resolveSource(null, 1))
    }

    @Test
    fun otherV1ChoiceIsKept() {
        assertEquals(MicSource.UNPROCESSED, resolveSource(MicSource.UNPROCESSED, 1))
    }

    @Test
    fun micChosenAfterMigrationIsRespected() {
        assertEquals(MicSource.MIC, resolveSource(MicSource.MIC, 2))
        assertEquals(MicSource.VOICE_RECOGNITION, resolveSource(null, 2))
    }
}