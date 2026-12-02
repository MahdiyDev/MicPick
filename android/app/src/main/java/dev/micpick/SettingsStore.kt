package dev.micpick

import android.content.Context
import dev.micpick.audio.InputMode
import dev.micpick.audio.MicSource
import dev.micpick.audio.Profile
import dev.micpick.audio.Volume
import dev.micpick.session.StreamSettings
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

data class AppSettings(
    val stream: StreamSettings = StreamSettings(),
    val lastDeviceAddress: String? = null,
    val tutorialDone: Boolean = false,
)

/** Persistent user settings (SharedPreferences), exposed as a StateFlow for the UI. */
class SettingsStore(context: Context) {
    private val prefs = context.getSharedPreferences("micpick", Context.MODE_PRIVATE)
    private val _settings = MutableStateFlow(load())
    val settings: StateFlow<AppSettings> = _settings.asStateFlow()

    val current: AppSettings get() = _settings.value

    private fun load(): AppSettings {
        val rate = prefs.getInt(KEY_RATE, 0)
        return AppSettings(
            stream = StreamSettings(
                profile = Profile.fromId(prefs.getInt(KEY_PROFILE, Profile.BALANCED.id)),
                rateOverride = rate.takeIf { it > 0 },
                micSource = loadSource(),
                synthetic = prefs.getBoolean(KEY_SYNTHETIC, false),
                inputMode = InputMode.entries.firstOrNull { it.name == prefs.getString(KEY_INPUT, null) } ?: InputMode.MIC,
                micVolume = prefs.getInt(KEY_MIC_VOLUME, 100).coerceIn(0, Volume.MAX),
                deviceVolume = prefs.getInt(KEY_DEVICE_VOLUME, 100).coerceIn(0, Volume.MAX),
            ),
            lastDeviceAddress = prefs.getString(KEY_DEVICE, null),
            tutorialDone = prefs.getBoolean(KEY_TUTORIAL, false),
        )
    }

    /**
     * Settings v1 stored MIC as the default source. v2 moves those users to VOICE_RECOGNITION once
     * (and persists it); a source the user picks afterwards is kept as is.
     */
    private fun loadSource(): MicSource {
        val stored = MicSource.entries.firstOrNull { it.name == prefs.getString(KEY_SOURCE, null) }
        val version = prefs.getInt(KEY_VERSION, 1)
        val source = resolveSource(stored, version)
        // Persist the migration, or the next launch would read MIC again.
        if (version < 2) prefs.edit().putInt(KEY_VERSION, 2).putString(KEY_SOURCE, source.name).apply()
        return source
    }

    fun update(f: (AppSettings) -> AppSettings) {
        val n = f(_settings.value)
        _settings.value = n
        prefs.edit()
            .putInt(KEY_PROFILE, n.stream.profile.id)
            .putInt(KEY_RATE, n.stream.rateOverride ?: 0)
            .putString(KEY_SOURCE, n.stream.micSource.name)
            .putBoolean(KEY_SYNTHETIC, n.stream.synthetic)
            .putString(KEY_INPUT, n.stream.inputMode.name)
            .putInt(KEY_MIC_VOLUME, n.stream.micVolume)
            .putInt(KEY_DEVICE_VOLUME, n.stream.deviceVolume)
            .putString(KEY_DEVICE, n.lastDeviceAddress)
            .putBoolean(KEY_TUTORIAL, n.tutorialDone)
            .putInt(KEY_VERSION, 2)
            .apply()
    }

    private companion object {
        const val KEY_PROFILE = "profile"
        const val KEY_RATE = "rate_override"
        const val KEY_SOURCE = "mic_source"
        const val KEY_SYNTHETIC = "synthetic"
        const val KEY_DEVICE = "last_device"
        const val KEY_VERSION = "settings_version"
        const val KEY_TUTORIAL = "tutorial_done"
        const val KEY_INPUT = "input_mode"
        const val KEY_MIC_VOLUME = "mic_volume"
        const val KEY_DEVICE_VOLUME = "device_volume"
    }
}

/** Source to use given the stored one and the settings version (v1 defaulted to MIC). */
internal fun resolveSource(stored: MicSource?, version: Int): MicSource = when {
    version < 2 && (stored == null || stored == MicSource.MIC) -> MicSource.VOICE_RECOGNITION
    else -> stored ?: MicSource.VOICE_RECOGNITION
}
