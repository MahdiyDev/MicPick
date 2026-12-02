package dev.micpick.service

import android.Manifest
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.IBinder
import android.os.PowerManager
import android.media.projection.MediaProjection
import android.media.projection.MediaProjectionManager
import androidx.core.app.NotificationCompat
import androidx.core.app.ServiceCompat
import androidx.core.content.ContextCompat
import dev.micpick.MicPickApp
import dev.micpick.R
import dev.micpick.session.LinkState
import dev.micpick.session.SessionState
import dev.micpick.transport.RfcommConnector
import dev.micpick.ui.MainActivity
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.launch

/**
 * Foreground service that keeps the Bluetooth link and microphone capture alive with the screen
 * off. It is started with type microphone|connectedDevice while the app is visible (required on
 * Android 14+), so the PC can switch the mic on later even when the app is in the background.
 */
class MicService : Service() {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main)
    private var wakeLock: PowerManager.WakeLock? = null
    private var observing = false
    private var hasProjectionType = false

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        val app = MicPickApp.get(this)
        when (intent?.action) {
            ACTION_CONNECT -> {
                val address = intent.getStringExtra(EXTRA_ADDRESS)
                if (!goForeground(app.session.state.value)) return START_NOT_STICKY
                val connector = address?.let { RfcommConnector.forAddress(this, it) }
                if (connector == null || !MicPickApp.hasBluetoothPermission(this)) {
                    stopSelfCleanly()
                    return START_NOT_STICKY
                }
                acquireWakeLock()
                app.session.connect(connector)
                observe()
            }
            ACTION_DISCONNECT -> {
                app.session.disconnect()
                stopSelfCleanly()
            }
            ACTION_TOGGLE_MIC -> app.session.setMicEnabled(!app.session.state.value.micWanted)
            ACTION_PROJECTION -> {
                // Device-audio consent from the activity. The mediaProjection FGS type must be added
                // after consent and before getMediaProjection() (Android 14+).
                val data = intent.dataIntentCompat() ?: return START_NOT_STICKY
                if (Build.VERSION.SDK_INT >= 29 && app.session.state.value.link != LinkState.IDLE) {
                    hasProjectionType = true
                    if (!goForeground(app.session.state.value)) return START_NOT_STICKY
                    val mpm = getSystemService(MediaProjectionManager::class.java)
                    app.projection.also { app.projection = null }?.stop()
                    app.projection = mpm.getMediaProjection(intent.getIntExtra(EXTRA_RESULT_CODE, 0), data)?.also { p ->
                        p.registerCallback(object : MediaProjection.Callback() {
                            // Stopped from the system "sharing" chip: capture would only deliver silence, so stop the mic.
                            override fun onStop() {
                                if (app.projection === p) { app.projection = null; app.session.setMicEnabled(false) }
                            }
                        }, null)
                    }
                    if (intent.getBooleanExtra(EXTRA_START_MIC, false)) app.session.setMicEnabled(true)
                    else app.session.settingsChanged()
                }
            }
            else -> {
                // Restarted by the system without an intent: nothing to resume safely.
                if (app.session.state.value.link == LinkState.IDLE) stopSelfCleanly()
            }
        }
        return START_NOT_STICKY
    }

    private fun goForeground(s: SessionState): Boolean {
        createChannel()
        var types = 0
        if (Build.VERSION.SDK_INT >= 29) {
            types = ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE
            if (hasProjectionType) types = types or ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION
            // The microphone FGS type exists from API 30; on API 29 capture is allowed without it.
            if (Build.VERSION.SDK_INT >= 30 && MicPickApp.hasPermission(this, Manifest.permission.RECORD_AUDIO))
                types = types or ServiceInfo.FOREGROUND_SERVICE_TYPE_MICROPHONE
        }
        return try {
            ServiceCompat.startForeground(this, NOTIFICATION_ID, buildNotification(s), types)
            true
        } catch (e: Exception) {
            // e.g. ForegroundServiceStartNotAllowedException when started from the background.
            stopSelf()
            false
        }
    }

    private fun observe() {
        if (observing) return
        observing = true
        val session = MicPickApp.get(this).session
        scope.launch {
            session.state
                .map { NotifKey(it.link, it.micWanted, it.target, it.serverName) }
                .distinctUntilChanged()
                .collect { key ->
                    if (key.link == LinkState.IDLE) {
                        stopSelfCleanly()
                    } else {
                        getSystemService(NotificationManager::class.java)
                            .notify(NOTIFICATION_ID, buildNotification(session.state.value))
                    }
                }
        }
    }

    private data class NotifKey(val link: LinkState, val mic: Boolean, val target: String?, val server: String?)

    private fun buildNotification(s: SessionState): Notification {
        val open = PendingIntent.getActivity(this, 0, Intent(this, MainActivity::class.java),
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT)
        val disconnect = PendingIntent.getService(this, 1, Intent(this, MicService::class.java).setAction(ACTION_DISCONNECT),
            PendingIntent.FLAG_IMMUTABLE)
        val toggle = PendingIntent.getService(this, 2, Intent(this, MicService::class.java).setAction(ACTION_TOGGLE_MIC),
            PendingIntent.FLAG_IMMUTABLE)
        val who = s.serverName ?: s.target ?: "PC"
        val text = when (s.link) {
            LinkState.CONNECTING, LinkState.HANDSHAKING -> getString(R.string.notif_connecting, who)
            LinkState.READY -> getString(R.string.notif_ready, who)
            LinkState.STREAMING -> getString(R.string.notif_streaming, who)
            LinkState.RECONNECT_WAIT -> getString(R.string.notif_reconnecting, who)
            LinkState.IDLE -> getString(R.string.notif_idle)
        }
        return NotificationCompat.Builder(this, CHANNEL_ID)
            .setSmallIcon(R.drawable.ic_stat_mic)
            .setContentTitle(getString(R.string.app_name))
            .setContentText(text)
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .setCategory(NotificationCompat.CATEGORY_SERVICE)
            .setForegroundServiceBehavior(NotificationCompat.FOREGROUND_SERVICE_IMMEDIATE)
            .setContentIntent(open)
            .addAction(0, getString(if (s.micWanted) R.string.mic_stop else R.string.mic_start), toggle)
            .addAction(0, getString(R.string.disconnect), disconnect)
            .build()
    }

    private fun createChannel() {
        val ch = NotificationChannel(CHANNEL_ID, getString(R.string.notif_channel), NotificationManager.IMPORTANCE_LOW)
        getSystemService(NotificationManager::class.java).createNotificationChannel(ch)
    }

    private fun acquireWakeLock() {
        if (wakeLock?.isHeld == true) return
        val pm = getSystemService(Context.POWER_SERVICE) as PowerManager
        // Keeps the CPU running for capture + Bluetooth with the screen off. Released on disconnect.
        wakeLock = pm.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "MicPick:session").apply {
            setReferenceCounted(false)
            acquire()
        }
    }

    private fun stopSelfCleanly() {
        MicPickApp.get(this).run { projection.also { projection = null }?.stop() }
        hasProjectionType = false
        wakeLock?.let { if (it.isHeld) it.release() }
        wakeLock = null
        ServiceCompat.stopForeground(this, ServiceCompat.STOP_FOREGROUND_REMOVE)
        stopSelf()
    }

    override fun onDestroy() {
        wakeLock?.let { if (it.isHeld) it.release() }
        scope.cancel()
        super.onDestroy()
    }

    companion object {
        private const val CHANNEL_ID = "micpick_session"
        private const val NOTIFICATION_ID = 1
        const val ACTION_CONNECT = "dev.micpick.CONNECT"
        const val ACTION_DISCONNECT = "dev.micpick.DISCONNECT"
        const val ACTION_TOGGLE_MIC = "dev.micpick.TOGGLE_MIC"
        const val EXTRA_ADDRESS = "address"
        const val ACTION_PROJECTION = "dev.micpick.PROJECTION"
        private const val EXTRA_RESULT_CODE = "result_code"
        private const val EXTRA_DATA = "data"
        private const val EXTRA_START_MIC = "start_mic"

        /** Hands the device-audio consent result to the running service. */
        fun provideProjection(ctx: Context, resultCode: Int, data: Intent, startMic: Boolean) {
            ctx.startService(Intent(ctx, MicService::class.java).setAction(ACTION_PROJECTION)
                .putExtra(EXTRA_RESULT_CODE, resultCode).putExtra(EXTRA_DATA, data).putExtra(EXTRA_START_MIC, startMic))
        }

        private fun Intent.dataIntentCompat(): Intent? =
            if (Build.VERSION.SDK_INT >= 33) getParcelableExtra(EXTRA_DATA, Intent::class.java)
            else @Suppress("DEPRECATION") getParcelableExtra(EXTRA_DATA)

        fun connect(ctx: Context, address: String) {
            ContextCompat.startForegroundService(ctx,
                Intent(ctx, MicService::class.java).setAction(ACTION_CONNECT).putExtra(EXTRA_ADDRESS, address))
        }

        fun disconnect(ctx: Context) {
            ctx.startService(Intent(ctx, MicService::class.java).setAction(ACTION_DISCONNECT))
        }
    }
}
