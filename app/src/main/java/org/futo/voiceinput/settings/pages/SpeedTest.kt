package org.futo.voiceinput.settings.pages

import android.text.format.Formatter
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBars
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.systemBars
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.windowInsetsBottomHeight
import androidx.compose.foundation.layout.windowInsetsTopHeight
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.navigation.NavHostController
import androidx.navigation.compose.rememberNavController
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.futo.voiceinput.R
import org.futo.voiceinput.loadRecognizerSettings
import org.futo.voiceinput.settings.CPU_THREADS
import org.futo.voiceinput.settings.LANGUAGE_TOGGLES
import org.futo.voiceinput.settings.ScreenTitle
import org.futo.voiceinput.settings.useDataStore
import org.futo.voiceinput.shared.CpuThreads
import org.futo.voiceinput.shared.types.ModelLoader
import org.futo.voiceinput.shared.types.getLanguageFromWhisperString
import org.futo.voiceinput.speed.SpeedPlan
import org.futo.voiceinput.speed.SpeedTest
import org.futo.voiceinput.theme.Typography
import java.util.Locale

/** Fork 1.15.0: Advanced → Speed test. */
@Composable
fun SpeedTestScreen(navController: NavHostController = rememberNavController()) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val threads = useDataStore(CPU_THREADS)
    val languages = useDataStore(LANGUAGE_TOGGLES).value.mapNotNull { getLanguageFromWhisperString(it) }.toSet()
    var models by remember { mutableStateOf<List<ModelLoader>?>(null) }
    var inUse by remember { mutableStateOf<List<String>>(emptyList()) }
    var selected by remember { mutableStateOf<Set<String>>(emptySet()) }
    LaunchedEffect(Unit) {
        val (list, used) = withContext(Dispatchers.IO) {
            val c = context.loadRecognizerSettings().modelRunConfiguration
            SpeedTest.available(context) to (listOf(c.primaryModel) + c.languageSpecificModels.values).map { it.id }
        }
        models = list; inUse = used
        selected = list.map { it.id }.filter { it in used }.toSet().ifEmpty { list.map { it.id }.take(1).toSet() }
    }
    var progress by remember { mutableStateOf<SpeedTest.Progress?>(null) }
    val runs = remember { mutableStateListOf<SpeedPlan.Run>() }
    var job by remember { mutableStateOf<Job?>(null) }

    // the screen stays on during the test (a sleeping phone clocks its cores down)
    val view = LocalView.current
    val running = progress != null
    DisposableEffect(running) {
        view.keepScreenOn = running
        onDispose { view.keepScreenOn = false }
    }

    Column(Modifier.fillMaxSize()) {
        Spacer(Modifier.windowInsetsTopHeight(WindowInsets.systemBars))
        Column(Modifier.weight(1f).verticalScroll(rememberScrollState())) {
            ScreenTitle(stringResource(R.string.lynx_speed_title), showBack = true, navController = navController)
            SpeedTestContent(models, inUse, selected, { id, on -> selected = if (on) selected + id else selected - id }, progress, runs,
                currentThreads = threads.value.let { if (it == 0) CpuThreads.resolve(0) else it }, onApply = { threads.setValue(it) })
        }
        SpeedTestActions(running, enabled = selected.isNotEmpty() && models != null, onStart = {
            runs.clear()
            progress = SpeedTest.Progress(null, 0, 0, 1)
            job = scope.launch {
                try {
                    SpeedTest.run(context, models.orEmpty().filter { it.id in selected }.sortedByDescending { it.id in inUse }, languages,
                        onProgress = { p -> scope.launch { if (job?.isActive == true) progress = p } },
                        onRun = { r -> scope.launch { runs.add(r) } })
                } finally { progress = null }
            }
        }, onStop = { job?.cancel() })
    }
}

/** Stateless body (rendered by the screenshot tests). [models] null = still looking. */
@Composable
fun SpeedTestContent(
    models: List<ModelLoader>?, inUse: List<String>, selected: Set<String>, onToggle: (String, Boolean) -> Unit,
    progress: SpeedTest.Progress?, runs: List<SpeedPlan.Run>, currentThreads: Int, onApply: (Int) -> Unit,
) {
    val muted = MaterialTheme.colorScheme.onSurfaceVariant
    Text(stringResource(R.string.lynx_speed_intro), style = Typography.Body.RegularMl, color = muted, modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp))
    if (progress == null) {
        SettingsSeparator(stringResource(R.string.lynx_speed_models))
        when {
            models == null -> LinearProgressIndicator(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 16.dp))
            models.isEmpty() -> Text(stringResource(R.string.lynx_speed_no_models), style = Typography.Body.RegularMl, color = muted, modifier = Modifier.padding(start = 76.dp, end = 16.dp, top = 8.dp))
            else -> for (m in models) CheckRow(stringResource(m.name), if (m.id in inUse) stringResource(R.string.lynx_speed_in_use) else null, m.id in selected) { onToggle(m.id, it) }
        }
    } else {
        Column(Modifier.padding(horizontal = 16.dp, vertical = 16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            val name = models?.firstOrNull { it.id == progress.modelId }?.let { stringResource(it.name) }
            Text(
                if (name == null) stringResource(R.string.lynx_speed_preparing)
                else stringResource(R.string.lynx_speed_running, name, progress.threads, progress.step, progress.steps),
                style = Typography.Body.MediumMl, color = MaterialTheme.colorScheme.onBackground,
            )
            if (name == null) LinearProgressIndicator(Modifier.fillMaxWidth())
            else LinearProgressIndicator(progress = { (progress.step - 1f) / progress.steps }, modifier = Modifier.fillMaxWidth())
        }
    }
    if (runs.isNotEmpty()) {
        SettingsSeparator(stringResource(R.string.lynx_speed_results))
        Text(stringResource(R.string.lynx_speed_hint), style = Typography.SmallMl, color = muted, modifier = Modifier.padding(horizontal = 16.dp))
        // one scale for all bars, so models can be compared at a glance
        val slowest = runs.filter { it.ok }.maxOfOrNull { it.secondsPer10 } ?: 1.0
        for ((id, list) in runs.groupBy { it.modelId }) {
            val name = models?.firstOrNull { it.id == id }?.let { stringResource(it.name) } ?: id
            ResultCard(name, list, slowest)
        }
        // advice for the model in use (else the first one tested), once the test is over
        val adviceId = inUse.firstOrNull { id -> runs.any { it.modelId == id && it.ok } } ?: runs.firstOrNull { it.ok }?.modelId
        val best = if (progress == null) SpeedPlan.best(runs.filter { it.modelId == adviceId }) else null
        if (best != null) {
            Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                val name = models?.firstOrNull { it.id == adviceId }?.let { stringResource(it.name) } ?: ""
                Text(stringResource(R.string.lynx_speed_advice, name, best.threads), style = Typography.Body.MediumMl, color = MaterialTheme.colorScheme.onBackground)
                if (best.threads == currentThreads) Text(stringResource(R.string.lynx_speed_applied, best.threads), style = Typography.Body.RegularMl, color = muted)
                else Button(onClick = { onApply(best.threads) }) { Text(stringResource(R.string.lynx_speed_apply, best.threads)) }
            }
        }
    }
    Spacer(Modifier.height(16.dp))
}

private fun oneDecimal(v: Double) = String.format(Locale.getDefault(), "%.1f", v)

@Composable
private fun ResultCard(name: String, runs: List<SpeedPlan.Run>, slowest: Double) {
    val context = LocalContext.current
    val muted = MaterialTheme.colorScheme.onSurfaceVariant
    val best = SpeedPlan.best(runs)
    Surface(color = MaterialTheme.colorScheme.surfaceContainerHigh, shape = RoundedCornerShape(16.dp), modifier = Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 8.dp)) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            Text(name, style = Typography.Body.MediumMl, color = MaterialTheme.colorScheme.onSurface)
            for (r in runs.sortedBy { it.threads }) Row(verticalAlignment = Alignment.CenterVertically) {
                Text(stringResource(R.string.lynx_speed_threads, r.threads), style = Typography.SmallMl, color = muted, modifier = Modifier.width(76.dp))
                Box(Modifier.weight(1f).height(10.dp)) {
                    if (r.ok) Box(Modifier.fillMaxWidth((r.secondsPer10 / slowest).toFloat().coerceIn(0.02f, 1f)).height(10.dp)
                        .background(if (r === best) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outline, RoundedCornerShape(5.dp)))
                }
                Text(
                    if (r.ok) stringResource(R.string.lynx_speed_seconds, oneDecimal(r.secondsPer10)) else stringResource(R.string.lynx_speed_failed),
                    style = Typography.SmallMl, color = MaterialTheme.colorScheme.onSurface, textAlign = TextAlign.End, modifier = Modifier.width(if (r.ok) 52.dp else 96.dp),
                )
                Text(if (r === best) stringResource(R.string.lynx_speed_best) else "", style = Typography.SmallMl, color = MaterialTheme.colorScheme.primary,
                    textAlign = TextAlign.End, modifier = Modifier.width(40.dp))
            }
            if (best != null) {
                Text(stringResource(R.string.lynx_speed_ram, Formatter.formatShortFileSize(context, runs.maxOf { it.ramBytes }), oneDecimal(best.loadMs / 1000.0)), style = Typography.SmallMl, color = muted)
                Text(stringResource(R.string.lynx_speed_heard, best.text), style = Typography.SmallMl, color = muted)
            }
        }
    }
}

@Composable
fun SpeedTestActions(running: Boolean, enabled: Boolean, onStart: () -> Unit, onStop: () -> Unit) {
    Surface(tonalElevation = 3.dp, color = MaterialTheme.colorScheme.surfaceContainer) {
        Column {
            HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
            Row(Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 12.dp), horizontalArrangement = Arrangement.End) {
                if (running) OutlinedButton(onClick = onStop) { Text(stringResource(R.string.lynx_speed_cancel)) }
                else Button(onClick = onStart, enabled = enabled) { Text(stringResource(R.string.lynx_speed_start)) }
            }
            Spacer(Modifier.windowInsetsBottomHeight(WindowInsets.navigationBars))
        }
    }
}
