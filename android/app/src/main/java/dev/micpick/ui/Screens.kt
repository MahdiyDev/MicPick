package dev.micpick.ui

import android.Manifest
import android.app.Activity
import android.media.projection.MediaProjectionManager
import android.annotation.SuppressLint
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Build
import android.os.PowerManager
import android.provider.Settings
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.annotation.StringRes
import androidx.appcompat.app.AppCompatDelegate
import androidx.core.os.LocaleListCompat
import androidx.compose.animation.core.RepeatMode
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material.icons.filled.Info
import androidx.compose.material.icons.filled.Settings
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.FilterChip
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TopAppBar
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.LifecycleResumeEffect
import dev.micpick.BuildConfig
import dev.micpick.MicPickApp
import dev.micpick.R
import dev.micpick.audio.InputMode
import dev.micpick.audio.Volume
import androidx.compose.material3.Slider
import androidx.compose.material3.SliderDefaults
import dev.micpick.audio.MicSource
import dev.micpick.audio.Profile
import dev.micpick.protocol.Proto
import dev.micpick.service.MicService
import dev.micpick.session.LinkState
import dev.micpick.session.SessionState
import dev.micpick.session.StreamSettings
import dev.micpick.transport.PairedDevice
import dev.micpick.transport.RfcommConnector

private enum class Screen { MAIN, SETTINGS, PERMISSIONS, ABOUT }

/** First-run tutorial. Steps advance by themselves when their condition is met (see MainScreen). */
private enum class TutStep(@StringRes val title: Int, @StringRes val text: Int) {
    WELCOME(R.string.tut_welcome_title, R.string.tut_welcome_text),
    PERMISSIONS(R.string.tut_perm_title, R.string.tut_perm_text),
    PAIR(R.string.tut_pair_title, R.string.tut_pair_text),
    PC_APP(R.string.tut_pc_title, R.string.tut_pc_text),
    SELECT_PC(R.string.tut_select_title, R.string.tut_select_text),
    CONNECT(R.string.tut_connect_title, R.string.tut_connect_text),
    START_MIC(R.string.tut_mic_title, R.string.tut_mic_text),
    DONE(R.string.tut_done_title, R.string.tut_done_text),
}

private fun requiredPermissions(): List<String> = buildList {
    if (Build.VERSION.SDK_INT >= 31) add(Manifest.permission.BLUETOOTH_CONNECT)
    add(Manifest.permission.RECORD_AUDIO)
    if (Build.VERSION.SDK_INT >= 33) add(Manifest.permission.POST_NOTIFICATIONS)
}

private fun isIgnoringBatteryOptimizations(ctx: Context): Boolean =
    (ctx.getSystemService(Context.POWER_SERVICE) as PowerManager).isIgnoringBatteryOptimizations(ctx.packageName)

@SuppressLint("BatteryLife") // a continuous microphone stream is the documented exemption use case
private fun requestBatteryExemption(ctx: Context) {
    val i = Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS, Uri.parse("package:${ctx.packageName}"))
    try { ctx.startActivity(i) } catch (_: Exception) {
        ctx.startActivity(Intent(Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS))
    }
}

@Composable
private fun profileLabel(p: Profile) = stringResource(when (p) {
    Profile.LOW_LATENCY -> R.string.profile_low
    Profile.BALANCED -> R.string.profile_balanced
    Profile.HIGH_QUALITY -> R.string.profile_high
})

@Composable
private fun sourceLabel(m: MicSource) = stringResource(when (m) {
    MicSource.VOICE_RECOGNITION -> R.string.source_vr
    MicSource.MIC -> R.string.source_mic
    MicSource.VOICE_COMMUNICATION -> R.string.source_comm
    MicSource.UNPROCESSED -> R.string.source_unprocessed
    MicSource.CAMCORDER -> R.string.source_camcorder
})

/** Pulsing outline that points at the control the current tutorial step asks the user to tap. */
@Composable
private fun Modifier.tutorialHighlight(on: Boolean, shape: Shape = RoundedCornerShape(12.dp)): Modifier {
    if (!on) return this
    val alpha by rememberInfiniteTransition(label = "tut").animateFloat(
        0.25f, 1f, infiniteRepeatable(tween(700), RepeatMode.Reverse), label = "tutAlpha",
    )
    return this.border(3.dp, MaterialTheme.colorScheme.tertiary.copy(alpha = alpha), shape).padding(4.dp)
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun MicPickRoot() {
    val ctx = LocalContext.current
    val app = MicPickApp.get(ctx)
    var screen by rememberSaveable { mutableStateOf(Screen.MAIN) }
    // Index into TutStep, or -1 when the tutorial is not shown. Starts automatically on first launch.
    var tutIndex by rememberSaveable { mutableIntStateOf(if (app.settings.current.tutorialDone) -1 else 0) }
    var resumeTick by remember { mutableIntStateOf(0) }
    LifecycleResumeEffect(Unit) {
        resumeTick++
        onPauseOrDispose {}
    }
    val permLauncher = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) {
        resumeTick++
    }
    BackHandler(enabled = screen != Screen.MAIN) { screen = Screen.MAIN }
    val endTutorial = {
        tutIndex = -1
        app.settings.update { it.copy(tutorialDone = true) }
    }

    Scaffold(
        topBar = {
            TopAppBar(
                title = {
                    Text(when (screen) {
                        Screen.MAIN -> stringResource(R.string.app_name)
                        Screen.SETTINGS -> stringResource(R.string.screen_settings)
                        Screen.PERMISSIONS -> stringResource(R.string.screen_permissions)
                        Screen.ABOUT -> stringResource(R.string.screen_about)
                    })
                },
                navigationIcon = {
                    if (screen != Screen.MAIN) IconButton(onClick = { screen = Screen.MAIN }) {
                        Icon(Icons.AutoMirrored.Filled.ArrowBack, contentDescription = stringResource(R.string.back))
                    }
                },
                actions = {
                    if (screen == Screen.MAIN) {
                        val tutLabel = stringResource(R.string.tutorial)
                        IconButton(onClick = { tutIndex = 0 }) {
                            Text("?", fontSize = 22.sp, fontWeight = FontWeight.Bold,
                                modifier = Modifier.semantics { contentDescription = tutLabel })
                        }
                        IconButton(onClick = { screen = Screen.SETTINGS }) {
                            Icon(Icons.Filled.Settings, stringResource(R.string.screen_settings))
                        }
                        IconButton(onClick = { screen = Screen.ABOUT }) {
                            Icon(Icons.Filled.Info, stringResource(R.string.screen_about))
                        }
                    }
                },
            )
        },
    ) { pad ->
        Box(Modifier.padding(pad).fillMaxSize()) {
            // resumeTick is read so permission/device state refreshes after returning to the app.
            val tick = resumeTick
            when (screen) {
                Screen.MAIN -> MainScreen(
                    app, tick,
                    onOpenPermissions = { screen = Screen.PERMISSIONS },
                    requestPermissions = { permLauncher.launch(requiredPermissions().toTypedArray()) },
                    tutStep = TutStep.entries.getOrNull(tutIndex),
                    onTutNext = { if (tutIndex >= TutStep.entries.size - 1) endTutorial() else tutIndex++ },
                    onTutSkip = endTutorial,
                )
                Screen.SETTINGS -> SettingsScreen(app, onOpenPermissions = { screen = Screen.PERMISSIONS })
                Screen.PERMISSIONS -> PermissionsScreen(tick) { permLauncher.launch(requiredPermissions().toTypedArray()) }
                Screen.ABOUT -> AboutScreen()
            }
        }
    }
}

// ---------------------------------------------------------------------------------------------

@Composable
private fun MainScreen(
    app: MicPickApp,
    tick: Int,
    onOpenPermissions: () -> Unit,
    requestPermissions: () -> Unit,
    tutStep: TutStep?,
    onTutNext: () -> Unit,
    onTutSkip: () -> Unit,
) {
    val ctx = LocalContext.current
    val s by app.session.state.collectAsState()
    val settings by app.settings.settings.collectAsState()
    val btOk = MicPickApp.hasBluetoothPermission(ctx).also { tick.hashCode() }
    val micOk = MicPickApp.hasPermission(ctx, Manifest.permission.RECORD_AUDIO)
    val devices = remember(tick, btOk) { if (btOk) RfcommConnector.pairedDevices(ctx) else emptyList() }
    var selected by rememberSaveable { mutableStateOf(settings.lastDeviceAddress) }
    val active = s.link != LinkState.IDLE
    val live = s.link == LinkState.STREAMING
    val permsOk = btOk && (micOk || settings.stream.synthetic)
    val selectedOk = selected != null && devices.any { it.address == selected }
    var notice by remember { mutableStateOf<String?>(null) }

    // Phone-audio consent (MediaProjection). The service turns the result into a projection.
    var pendingStartMic by remember { mutableStateOf(false) }
    val deniedText = stringResource(R.string.device_audio_denied)
    val projectionLauncher = rememberLauncherForActivityResult(ActivityResultContracts.StartActivityForResult()) { r ->
        val data = r.data
        if (r.resultCode == Activity.RESULT_OK && data != null) {
            MicService.provideProjection(ctx, r.resultCode, data, pendingStartMic)
            notice = null
        } else {
            notice = deniedText
            // Asked while live means the stream is still the mic: show that instead of the refused mode.
            if (!pendingStartMic) app.settings.update { it.copy(stream = it.stream.copy(inputMode = InputMode.MIC)) }
        }
    }
    fun needsProjection(mode: InputMode) =
        mode != InputMode.MIC && Build.VERSION.SDK_INT >= 29 && app.projection == null && !settings.stream.synthetic
    fun askProjection(startMic: Boolean) {
        pendingStartMic = startMic
        projectionLauncher.launch(ctx.getSystemService(MediaProjectionManager::class.java).createScreenCaptureIntent())
    }

    // Tutorial: a step that is already satisfied moves on by itself.
    val stepDone = when (tutStep) {
        TutStep.PERMISSIONS -> permsOk
        TutStep.PAIR -> devices.isNotEmpty()
        TutStep.SELECT_PC -> selectedOk || active
        TutStep.CONNECT -> s.link == LinkState.READY || live
        TutStep.START_MIC -> live
        else -> false
    }
    LaunchedEffect(tutStep, stepDone) { if (stepDone) onTutNext() }

    Column(
        Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(horizontal = 16.dp, vertical = 8.dp),
        verticalArrangement = Arrangement.spacedBy(14.dp),
    ) {
        tutStep?.let { step ->
            TutorialCard(step, onTutNext, onTutSkip) {
                when (step) {
                    TutStep.PERMISSIONS -> Button(onClick = requestPermissions) { Text(stringResource(R.string.grant)) }
                    TutStep.PAIR -> OutlinedButton(onClick = { ctx.startActivity(Intent(Settings.ACTION_BLUETOOTH_SETTINGS)) }) {
                        Text(stringResource(R.string.open_bt_settings))
                    }
                    else -> {}
                }
            }
        }

        if (!permsOk) {
            Card(
                colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.errorContainer),
                modifier = Modifier.tutorialHighlight(tutStep == TutStep.PERMISSIONS),
            ) {
                Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    Text(stringResource(R.string.perm_needed), fontWeight = FontWeight.Bold)
                    Text(stringResource(if (!btOk) R.string.perm_bt_needed else R.string.perm_mic_needed),
                        style = MaterialTheme.typography.bodyMedium)
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        Button(onClick = requestPermissions) { Text(stringResource(R.string.grant)) }
                        TextButton(onClick = onOpenPermissions) { Text(stringResource(R.string.details)) }
                    }
                }
            }
        }

        StatusCard(
            s = s,
            canConnect = btOk && selectedOk,
            highlightConnect = tutStep == TutStep.CONNECT,
            onConnect = {
                val addr = selected ?: return@StatusCard
                app.settings.update { it.copy(lastDeviceAddress = addr) }
                MicService.connect(ctx, addr)
            },
            onDisconnect = { app.session.disconnect(); MicService.disconnect(ctx) },
        )

        if (!active) {
            PcPicker(devices, btOk, selected, tutStep == TutStep.SELECT_PC || tutStep == TutStep.PAIR) { selected = it }
        }

        Box(Modifier.fillMaxWidth(), contentAlignment = Alignment.Center) {
            Box(Modifier.tutorialHighlight(tutStep == TutStep.START_MIC, CircleShape)) {
                MicHero(s, enabled = active) {
                    when {
                        s.micWanted -> app.session.setMicEnabled(false)
                        needsProjection(settings.stream.inputMode) -> askProjection(startMic = true)
                        else -> app.session.setMicEnabled(true)
                    }
                }
            }
        }
        Text(
            when {
                !active -> stringResource(R.string.hint_connect_first)
                live -> stringResource(R.string.hint_live, s.serverName ?: s.target ?: "PC")
                else -> stringResource(R.string.hint_tap_start)
            },
            Modifier.fillMaxWidth(), textAlign = TextAlign.Center,
            style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        notice?.let { Text(it, color = MaterialTheme.colorScheme.error, style = MaterialTheme.typography.bodySmall) }

        InputTabs(settings.stream.inputMode) { mode ->
            app.settings.update { it.copy(stream = it.stream.copy(inputMode = mode)) }
            // Microphone only: end the screen-capture session so the "sharing" indicator goes away.
            if (mode == InputMode.MIC) app.projection.also { app.projection = null }?.stop()
            if (live && needsProjection(mode)) askProjection(startMic = false) else app.session.settingsChanged()
        }
        VolumeSliders(settings.stream) { mic, dev ->
            app.settings.update { it.copy(stream = it.stream.copy(micVolume = mic, deviceVolume = dev)) }
        }

        Section(stringResource(R.string.audio_quality)) {
            Tabs(Profile.entries.map { profileLabel(it) }, Profile.entries.indexOf(settings.stream.profile)) { i ->
                app.settings.update { it.copy(stream = it.stream.copy(profile = Profile.entries[i])) }
                app.session.settingsChanged()
            }
        }
        if (settings.stream.synthetic) {
            Text(stringResource(R.string.test_mode_note),
                color = MaterialTheme.colorScheme.tertiary, style = MaterialTheme.typography.bodySmall)
        }

        DetailsCard(s)
        Spacer(Modifier.height(8.dp))
    }
}

@Composable
private fun Section(title: String, content: @Composable () -> Unit) {
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Text(title.uppercase(), style = MaterialTheme.typography.labelMedium, fontWeight = FontWeight.SemiBold,
            color = MaterialTheme.colorScheme.onSurfaceVariant)
        content()
    }
}

/** Segmented tabs: the selected one is filled with the action colour. */
@Composable
private fun Tabs(labels: List<String>, selected: Int, enabled: (Int) -> Boolean = { true }, onSelect: (Int) -> Unit) {
    Row(
        Modifier.fillMaxWidth().clip(RoundedCornerShape(14.dp)).background(MaterialTheme.colorScheme.surfaceContainer).padding(4.dp),
        horizontalArrangement = Arrangement.spacedBy(4.dp),
    ) {
        labels.forEachIndexed { i, label ->
            val on = i == selected
            val ok = enabled(i)
            Box(
                Modifier.weight(1f).height(42.dp).clip(RoundedCornerShape(10.dp))
                    .background(if (on) MaterialTheme.colorScheme.primary else Color.Transparent)
                    .clickable(enabled = ok && !on) { onSelect(i) },
                contentAlignment = Alignment.Center,
            ) {
                Text(label, maxLines = 1, style = MaterialTheme.typography.labelLarge,
                    fontWeight = if (on) FontWeight.SemiBold else FontWeight.Medium,
                    color = when {
                        on -> MaterialTheme.colorScheme.onPrimary
                        ok -> MaterialTheme.colorScheme.onSurface
                        else -> MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = 0.5f)
                    })
            }
        }
    }
}

@Composable
private fun InputTabs(mode: InputMode, onSelect: (InputMode) -> Unit) {
    val modes = InputMode.entries
    val deviceOk = Build.VERSION.SDK_INT >= 29
    Section(stringResource(R.string.input_title)) {
        Tabs(
            listOf(stringResource(R.string.input_mic), stringResource(R.string.input_device), stringResource(R.string.input_both)),
            modes.indexOf(mode), enabled = { i -> deviceOk || modes[i] == InputMode.MIC },
        ) { onSelect(modes[it]) }
        Text(
            stringResource(when (mode) {
                InputMode.MIC -> R.string.input_mic_desc
                InputMode.DEVICE -> R.string.input_device_desc
                InputMode.BOTH -> R.string.input_both_desc
            }),
            style = MaterialTheme.typography.bodyMedium,
        )
        if (!deviceOk) Text(stringResource(R.string.device_audio_android10), style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant)
        else if (mode != InputMode.MIC) Text(stringResource(R.string.input_device_note), style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
}

/** Send volume: one slider per part being sent (two for mic + phone audio). Changes apply live. */
@Composable
private fun VolumeSliders(s: StreamSettings, onChange: (mic: Int, device: Int) -> Unit) {
    val showMic = s.inputMode != InputMode.DEVICE
    val showDevice = s.inputMode != InputMode.MIC
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(horizontal = 16.dp, vertical = 10.dp)) {
            if (showMic) VolumeRow(stringResource(R.string.volume_mic), s.micVolume) { onChange(it, s.deviceVolume) }
            if (showDevice) VolumeRow(stringResource(R.string.volume_device), s.deviceVolume) { onChange(s.micVolume, it) }
        }
    }
}

@Composable
private fun VolumeRow(label: String, percent: Int, onChange: (Int) -> Unit) {
    Column {
        Row(Modifier.fillMaxWidth().padding(top = 4.dp), verticalAlignment = Alignment.CenterVertically) {
            Text(label, Modifier.weight(1f), style = MaterialTheme.typography.bodyMedium)
            Text("$percent%", style = MaterialTheme.typography.labelLarge, fontFamily = FontFamily.Monospace,
                color = if (percent == 100) MaterialTheme.colorScheme.onSurfaceVariant else MaterialTheme.colorScheme.primary)
        }
        Slider(
            value = percent.toFloat(),
            onValueChange = { v ->
                val p = (Math.round(v / Volume.STEP) * Volume.STEP).coerceIn(0, Volume.MAX)
                if (p != percent) onChange(p)
            },
            valueRange = 0f..Volume.MAX.toFloat(),
            steps = Volume.MAX / Volume.STEP - 1,
            // 40 steps would draw a row of dots; the snapping is enough.
            colors = SliderDefaults.colors(activeTickColor = Color.Transparent, inactiveTickColor = Color.Transparent),
        )
    }
}

@Composable
private fun TutorialCard(step: TutStep, onNext: () -> Unit, onSkip: () -> Unit, action: @Composable () -> Unit) {
    val last = step == TutStep.entries.last()
    Card(colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.tertiaryContainer)) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            Text(stringResource(R.string.tut_step, step.ordinal + 1, TutStep.entries.size),
                style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.tertiary)
            Text(stringResource(step.title), style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.Bold)
            Text(stringResource(step.text), style = MaterialTheme.typography.bodyMedium)
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                action()
                Spacer(Modifier.weight(1f))
                if (!last) TextButton(onClick = onSkip) { Text(stringResource(R.string.tut_skip)) }
                Button(onClick = onNext) { Text(stringResource(if (last) R.string.tut_finish else R.string.tut_next)) }
            }
        }
    }
}

@Composable
private fun StatusCard(
    s: SessionState,
    canConnect: Boolean,
    highlightConnect: Boolean,
    onConnect: () -> Unit,
    onDisconnect: () -> Unit,
) {
    val (label, color) = when (s.link) {
        LinkState.IDLE -> stringResource(R.string.status_idle) to StateColors.Idle
        LinkState.CONNECTING -> stringResource(R.string.status_connecting, s.target ?: "") to StateColors.Busy
        LinkState.HANDSHAKING -> stringResource(R.string.status_handshaking) to StateColors.Busy
        LinkState.READY -> stringResource(R.string.status_ready) to StateColors.Ready
        LinkState.STREAMING -> stringResource(R.string.status_streaming) to StateColors.Live
        LinkState.RECONNECT_WAIT -> stringResource(R.string.status_reconnect, "%.1f".format(s.retryInMs / 1000.0),
            s.reconnectAttempt) to StateColors.Busy
    }
    Card(Modifier.fillMaxWidth()) {
        Row(Modifier.padding(16.dp), verticalAlignment = Alignment.CenterVertically) {
            Box(Modifier.size(40.dp).clip(CircleShape).background(color.copy(alpha = 0.16f)), contentAlignment = Alignment.Center) {
                Box(Modifier.size(14.dp).clip(CircleShape).background(color))
            }
            Spacer(Modifier.width(12.dp))
            Column(Modifier.weight(1f)) {
                Text(label, fontWeight = FontWeight.SemiBold, style = MaterialTheme.typography.titleMedium, maxLines = 2)
                if (s.link != LinkState.IDLE)
                    Text(stringResource(R.string.pc_label, s.serverName ?: s.target ?: "—"),
                        style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant,
                        maxLines = 1, overflow = TextOverflow.Ellipsis)
            }
            Spacer(Modifier.width(8.dp))
            if (s.link == LinkState.IDLE) {
                Button(onClick = onConnect, enabled = canConnect,
                    modifier = Modifier.tutorialHighlight(highlightConnect, RoundedCornerShape(24.dp))) {
                    Text(stringResource(R.string.connect))
                }
            } else {
                OutlinedButton(onClick = onDisconnect) { Text(stringResource(R.string.disconnect)) }
            }
        }
        // Technical detail from the connection layer (not translated).
        s.lastError?.let {
            Text(it, Modifier.padding(start = 16.dp, end = 16.dp, bottom = 14.dp),
                color = MaterialTheme.colorScheme.error, style = MaterialTheme.typography.bodySmall)
        }
    }
}

@Composable
private fun PcPicker(devices: List<PairedDevice>, btOk: Boolean, selected: String?, highlight: Boolean, onSelect: (String) -> Unit) {
    val ctx = LocalContext.current
    Card(Modifier.fillMaxWidth().tutorialHighlight(highlight)) {
        Column(Modifier.padding(vertical = 8.dp)) {
            Text(stringResource(R.string.choose_pc), Modifier.padding(horizontal = 16.dp, vertical = 6.dp),
                style = MaterialTheme.typography.labelMedium, fontWeight = FontWeight.SemiBold,
                color = MaterialTheme.colorScheme.onSurfaceVariant)
            if (devices.isEmpty()) {
                Text(stringResource(if (!btOk) R.string.no_devices_need_perm else R.string.no_devices),
                    Modifier.padding(horizontal = 16.dp), style = MaterialTheme.typography.bodyMedium)
                TextButton(onClick = { ctx.startActivity(Intent(Settings.ACTION_BLUETOOTH_SETTINGS)) },
                    modifier = Modifier.padding(horizontal = 8.dp)) { Text(stringResource(R.string.open_bt_settings)) }
            }
            val computer = stringResource(R.string.device_computer)
            devices.forEach { d ->
                val on = d.address == selected
                Row(
                    Modifier.fillMaxWidth().selectable(on) { onSelect(d.address) }
                        .background(if (on) MaterialTheme.colorScheme.primary.copy(alpha = 0.10f) else Color.Transparent)
                        .padding(horizontal = 8.dp, vertical = 2.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    RadioButton(selected = on, onClick = { onSelect(d.address) })
                    Column {
                        Text(d.name, fontWeight = if (on) FontWeight.SemiBold else FontWeight.Normal)
                        Text(d.address + if (d.looksLikeComputer) "  ·  $computer" else "",
                            style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                    }
                }
            }
        }
    }
}

/** Big round mic button; the ring around it shows the live input level. */
@Composable
private fun MicHero(s: SessionState, enabled: Boolean, onClick: () -> Unit) {
    val live = s.link == LinkState.STREAMING && s.micWanted
    val waiting = s.micWanted && !live
    val fill = when {
        !enabled -> MaterialTheme.colorScheme.surfaceVariant
        live -> StateColors.Live
        waiting -> StateColors.Busy
        else -> MaterialTheme.colorScheme.primary
    }
    val track = MaterialTheme.colorScheme.surfaceContainer
    val level = if (live) ((s.peakDb + 60f) / 60f).coerceIn(0f, 1f) else 0f
    val levelColor = when {
        s.peakDb > -3f -> StateColors.Live
        s.peakDb > -12f -> StateColors.Busy
        else -> StateColors.Ready
    }
    Box(Modifier.size(212.dp), contentAlignment = Alignment.Center) {
        Canvas(Modifier.fillMaxSize()) {
            val stroke = 10.dp.toPx()
            val inset = stroke / 2
            val arcSize = Size(size.width - stroke, size.height - stroke)
            drawArc(track, -90f, 360f, false, Offset(inset, inset), arcSize, style = Stroke(stroke))
            if (level > 0f) drawArc(levelColor, -90f, 360f * level, false, Offset(inset, inset), arcSize,
                style = Stroke(stroke, cap = StrokeCap.Round))
        }
        Surface(
            shape = CircleShape, color = fill,
            modifier = Modifier.size(168.dp).clip(CircleShape).clickable(enabled = enabled, onClick = onClick),
        ) {
            Box(contentAlignment = Alignment.Center) {
                Text(
                    stringResource(when {
                        live -> R.string.mic_btn_stop
                        waiting -> R.string.mic_btn_waiting
                        else -> R.string.mic_btn_start
                    }),
                    color = if (enabled) Color.White else MaterialTheme.colorScheme.onSurfaceVariant,
                    fontSize = 17.sp, fontWeight = FontWeight.Bold, lineHeight = 21.sp, textAlign = TextAlign.Center,
                )
            }
        }
    }
}

@Composable
private fun DetailsCard(s: SessionState) {
    var open by rememberSaveable { mutableStateOf(false) }
    Card(Modifier.fillMaxWidth()) {
        Row(
            Modifier.fillMaxWidth().clickable { open = !open }.padding(16.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Text(stringResource(R.string.details), Modifier.weight(1f), fontWeight = FontWeight.SemiBold)
            Text(if (open) "▴" else "▾", color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        if (open) {
            Column(Modifier.padding(start = 16.dp, end = 16.dp, bottom = 16.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                val f = s.format
                StatLine(stringResource(R.string.stat_format),
                    f?.let { stringResource(R.string.stat_format_value, it.sampleRate, it.frameMs) } ?: "—")
                StatLine(stringResource(R.string.stat_send_rate), if (s.link == LinkState.IDLE) "—" else "%.0f kbit/s".format(s.sendKbps))
                StatLine(stringResource(R.string.stat_sent_dropped), "${s.packetsSent} / ${s.packetsDropped}")
                StatLine(stringResource(R.string.stat_rtt), s.rttMs?.let { "%.1f ms".format(it) } ?: "—")
                val pc = s.pcStats
                StatLine(stringResource(R.string.stat_pc_recv_lost), pc?.let { "${it.packetsReceived} / ${it.packetsLost}" } ?: "—")
                StatLine(stringResource(R.string.stat_latency),
                    pc?.takeIf { it.latencyUs >= 0 }?.let { "%.1f ms".format(it.latencyUs / 1000.0) } ?: "—")
                if (s.link == LinkState.STREAMING) Text(stringResource(R.string.level_fmt, s.peakDb, s.rmsDb),
                    style = MaterialTheme.typography.bodySmall, fontFamily = FontFamily.Monospace)
                Text(stringResource(R.string.stats_rssi_note), style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }
    }
}

@Composable
private fun StatLine(k: String, v: String) {
    Row(Modifier.fillMaxWidth()) {
        Text(k, Modifier.weight(1f), style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
        Text(v, style = MaterialTheme.typography.bodyMedium, fontFamily = FontFamily.Monospace)
    }
}

// ---------------------------------------------------------------------------------------------

@Composable
private fun SettingsScreen(app: MicPickApp, onOpenPermissions: () -> Unit) {
    val ctx = LocalContext.current
    val settings by app.settings.settings.collectAsState()
    val st = settings.stream
    fun change(f: (StreamSettings) -> StreamSettings) {
        app.settings.update { it.copy(stream = f(it.stream)) }
        app.session.settingsChanged()
    }
    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Text(stringResource(R.string.settings_language), style = MaterialTheme.typography.titleMedium)
        // "" = follow the system language. AppCompat persists the choice and recreates the activity.
        val current = AppCompatDelegate.getApplicationLocales().toLanguageTags()
        listOf("" to stringResource(R.string.lang_system), "en" to "English", "ru" to "Русский", "uz" to "Oʻzbekcha")
            .forEach { (tag, name) ->
                ChoiceRow(name, current.substringBefore('-') == tag) {
                    AppCompatDelegate.setApplicationLocales(LocaleListCompat.forLanguageTags(tag))
                }
            }
        HorizontalDivider()
        Text(stringResource(R.string.settings_sample_rate), style = MaterialTheme.typography.titleMedium)
        Text(stringResource(R.string.settings_rate_auto_note), style = MaterialTheme.typography.bodySmall)
        val auto = stringResource(R.string.rate_auto)
        val rates = listOf<Int?>(null) + Proto.RATE_TABLE.toList()
        rates.forEach { r ->
            ChoiceRow(r?.let { "%.1f kHz".format(it / 1000.0) } ?: auto, st.rateOverride == r) { change { it.copy(rateOverride = r) } }
        }
        HorizontalDivider()
        Text(stringResource(R.string.settings_source), style = MaterialTheme.typography.titleMedium)
        MicSource.entries.forEach { m -> ChoiceRow(sourceLabel(m), st.micSource == m) { change { it.copy(micSource = m) } } }
        HorizontalDivider()
        Row(verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                Text(stringResource(R.string.settings_synthetic), style = MaterialTheme.typography.titleMedium)
                Text(stringResource(R.string.settings_synthetic_note), style = MaterialTheme.typography.bodySmall)
            }
            Switch(checked = st.synthetic, onCheckedChange = { v -> change { it.copy(synthetic = v) } })
        }
        HorizontalDivider()
        Text(stringResource(R.string.settings_background), style = MaterialTheme.typography.titleMedium)
        val exempt = isIgnoringBatteryOptimizations(ctx)
        Text(stringResource(if (exempt) R.string.battery_ok else R.string.battery_warn), style = MaterialTheme.typography.bodySmall)
        if (!exempt) OutlinedButton(onClick = { requestBatteryExemption(ctx) }) { Text(stringResource(R.string.allow_background)) }
        TextButton(onClick = onOpenPermissions) { Text(stringResource(R.string.manage_permissions)) }
    }
}

@Composable
private fun ChoiceRow(label: String, selected: Boolean, onClick: () -> Unit) {
    Row(Modifier.fillMaxWidth().selectable(selected, onClick = onClick), verticalAlignment = Alignment.CenterVertically) {
        RadioButton(selected, onClick)
        Text(label)
    }
}

@Composable
private fun PermissionsScreen(tick: Int, request: () -> Unit) {
    val ctx = LocalContext.current
    tick.hashCode()
    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp)) {
        PermRow(R.string.perm_bt_title, R.string.perm_bt_why, MicPickApp.hasBluetoothPermission(ctx))
        PermRow(R.string.perm_mic_title, R.string.perm_mic_why, MicPickApp.hasPermission(ctx, Manifest.permission.RECORD_AUDIO))
        if (Build.VERSION.SDK_INT >= 33) PermRow(R.string.perm_notif_title, R.string.perm_notif_why,
            MicPickApp.hasPermission(ctx, Manifest.permission.POST_NOTIFICATIONS))
        PermRow(R.string.perm_battery_title, R.string.perm_battery_why, isIgnoringBatteryOptimizations(ctx))
        Button(onClick = request, modifier = Modifier.fillMaxWidth()) { Text(stringResource(R.string.grant_missing)) }
        if (!isIgnoringBatteryOptimizations(ctx))
            OutlinedButton(onClick = { requestBatteryExemption(ctx) }, modifier = Modifier.fillMaxWidth()) {
                Text(stringResource(R.string.allow_background))
            }
        OutlinedButton(onClick = {
            ctx.startActivity(Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.parse("package:${ctx.packageName}")))
        }, modifier = Modifier.fillMaxWidth()) { Text(stringResource(R.string.open_app_settings)) }
        Text(stringResource(R.string.perm_denied_note), style = MaterialTheme.typography.bodySmall)
    }
}

@Composable
private fun PermRow(@StringRes title: Int, @StringRes why: Int, granted: Boolean) {
    Row(verticalAlignment = Alignment.CenterVertically) {
        Box(Modifier.size(12.dp).clip(CircleShape).background(if (granted) Color(0xFF43A047) else Color(0xFFE53935)))
        Spacer(Modifier.width(12.dp))
        Column(Modifier.weight(1f)) {
            Text(stringResource(title), fontWeight = FontWeight.SemiBold)
            Text(stringResource(why), style = MaterialTheme.typography.bodySmall)
        }
        Text(stringResource(if (granted) R.string.granted else R.string.missing), style = MaterialTheme.typography.bodySmall)
    }
}

@Composable
private fun AboutScreen() {
    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Text("MicPick ${BuildConfig.VERSION_NAME}", style = MaterialTheme.typography.headlineSmall)
        Text(stringResource(R.string.about_tagline))
        Text(stringResource(R.string.about_bt_only))
        Text(stringResource(R.string.about_protocol, Proto.VERSION, Proto.SERVICE_UUID.toString()))
        Text(stringResource(R.string.about_audio))
        Text(stringResource(R.string.about_requires), style = MaterialTheme.typography.bodySmall)
    }
}
