package dev.micpick

import android.Manifest
import android.app.Application
import android.content.Context
import android.content.pm.PackageManager
import android.os.Build
import android.os.Process
import android.provider.Settings
import android.util.Log
import androidx.core.content.ContextCompat
import android.media.projection.MediaProjection
import dev.micpick.audio.AudioCaptureException
import dev.micpick.audio.DeviceAudioSource
import dev.micpick.audio.FormatSelector
import dev.micpick.audio.InputMode
import dev.micpick.audio.MicCapture
import dev.micpick.audio.StereoSource
import dev.micpick.audio.PcmSource
import dev.micpick.audio.PlaybackCapture
import dev.micpick.audio.StreamFormat
import dev.micpick.audio.SyntheticSource
import dev.micpick.session.MicSession
import dev.micpick.session.SessionDeps
import dev.micpick.session.StreamSettings

class MicPickApp : Application() {
    lateinit var settings: SettingsStore
        private set
    lateinit var session: MicSession
        private set

    /** Consent for device-audio capture; held by MicService while it runs. */
    @Volatile var projection: MediaProjection? = null

    override fun onCreate() {
        super.onCreate()
        settings = SettingsStore(this)
        val phoneMask by lazy { FormatSelector.phoneRateMask() }
        session = MicSession(
            SessionDeps(
                deviceName = deviceName(),
                appVersion = BuildConfig.VERSION_NAME,
                phoneRateMask = { phoneMask },
                settings = { settings.current.stream },
                canRecord = { hasPermission(this, Manifest.permission.RECORD_AUDIO) },
                sourceFactory = { fmt, s -> createSource(fmt, s) },
                onAudioThreadStart = { Process.setThreadPriority(Process.THREAD_PRIORITY_URGENT_AUDIO) },
                log = { Log.i("MicPick", it) },
            ),
        )
        session.remoteProfile = { p ->
            settings.update { it.copy(stream = it.stream.copy(profile = p)) }
            session.settingsChanged()
        }
    }

    private fun createSource(fmt: StreamFormat, s: StreamSettings): PcmSource {
        if (fmt.synthetic) return SyntheticSource(fmt.sampleRate)
        val mic = { MicCapture(s.micSource, fmt.sampleRate, fmt.frameSamples) }
        if (s.inputMode == InputMode.MIC) return mic()
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) throw AudioCaptureException(getString(R.string.device_audio_android10))
        val p = projection ?: throw AudioCaptureException(getString(R.string.device_audio_needs_consent))
        val capture = PlaybackCapture(p, fmt.sampleRate)
        return if (s.inputMode == InputMode.DEVICE) DeviceAudioSource(capture, fmt.sampleRate) else StereoSource(mic(), capture, fmt.frameSamples)
    }

    private fun deviceName(): String {
        val userName = try {
            Settings.Global.getString(contentResolver, Settings.Global.DEVICE_NAME)
        } catch (_: Exception) {
            null
        }
        return userName?.takeIf { it.isNotBlank() } ?: "${Build.MANUFACTURER} ${Build.MODEL}"
    }

    companion object {
        fun hasPermission(ctx: Context, p: String) =
            ContextCompat.checkSelfPermission(ctx, p) == PackageManager.PERMISSION_GRANTED

        fun hasBluetoothPermission(ctx: Context) =
            Build.VERSION.SDK_INT < 31 || hasPermission(ctx, Manifest.permission.BLUETOOTH_CONNECT)

        fun get(ctx: Context) = ctx.applicationContext as MicPickApp
    }
}
