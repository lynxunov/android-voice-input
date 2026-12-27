package org.futo.voiceinput.shared.ui

import androidx.compose.ui.unit.Dp
import androidx.compose.runtime.setValue
import androidx.compose.runtime.getValue
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.Path
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.material3.TextButton
import androidx.compose.material3.OutlinedButton
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.defaultMinSize
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Settings
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.contentColorFor
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.MutableFloatState
import kotlinx.coroutines.flow.collectLatest
import androidx.compose.runtime.snapshotFlow
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Fill
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.text
import androidx.compose.ui.semantics.toggleableState
import androidx.compose.ui.state.ToggleableState
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.drawText
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.tooling.preview.Preview
import androidx.compose.ui.unit.Constraints
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.delay
import org.futo.voiceinput.shared.R
import org.futo.voiceinput.shared.types.Language
import org.futo.voiceinput.shared.types.MagnitudeState
import org.futo.voiceinput.shared.ui.theme.Typography
import kotlin.math.roundToInt

data class MicrophoneDeviceState(
    val bluetoothAvailable: Boolean,
    val bluetoothActive: Boolean,
    val bluetoothPreferredByUser: Boolean,
    val setBluetooth: (Boolean) -> Unit,
    val deviceName: String
)

@Composable
fun BoxScope.AnimatedRecognizeCircle(magnitude: MutableFloatState = mutableFloatStateOf(0.5f)) {
    // 1.13.0: the level arrives every 100 ms. Upstream eased each step from the previous *target* over 100 ms, so
    // the circle stopped and restarted every 100 ms and jumped when a value came early or late. Now it follows the
    // level continuously, frame by frame: quickly up (50 ms), smoothly down (180 ms).
    val shown = remember { mutableFloatStateOf(magnitude.floatValue) }
    LaunchedEffect(magnitude) {
        snapshotFlow { magnitude.floatValue }.collectLatest { target ->
            var last = withFrameNanos { it }
            while (kotlin.math.abs(shown.floatValue - target) > 0.002f) {
                withFrameNanos { now ->
                    val dt = ((now - last) / 1e9f).coerceIn(0f, 0.1f)
                    last = now
                    val tau = if (target > shown.floatValue) 0.05f else 0.18f
                    shown.floatValue += (target - shown.floatValue) * (1f - kotlin.math.exp(-dt / tau))
                }
            }
            shown.floatValue = target
        }
    }
    val radius = shown.floatValue
    val color = MaterialTheme.colorScheme.primaryContainer

    val radiusMod = with(LocalDensity.current) {
        80.dp.toPx()
    }

    Canvas(modifier = Modifier.matchParentSize()) {
        val drawRadius = radiusMod * (0.8f + radius * 2.0f)
        drawCircle(color = color, radius = drawRadius)
    }
}

@Composable
private fun FakeToast(modifier: Modifier, message: String?) {
    val visible = remember { mutableStateOf(false) }

    LaunchedEffect(message) {
        if(message != null) {
            visible.value = true
            delay(2500L)
            visible.value = false
        } else {
            visible.value = false
        }
    }

    if(message != null) {
        // 1.12.0: background inside the animated content - outside it, the pill showed before the text faded in
        // and a 32 dp blob stayed behind after the toast had faded out.
        AnimatedVisibility(
            visible = visible.value,
            modifier = modifier,
            enter = fadeIn(),
            exit = fadeOut()
        ) {
            Box(
                Modifier
                    .alpha(0.9f)
                    .background(MaterialTheme.colorScheme.surfaceDim, RoundedCornerShape(100))
                    .padding(16.dp)
            ) {
                Text(message, modifier = Modifier.align(Alignment.Center), style = Typography.labelSmall, color = MaterialTheme.colorScheme.onSurface)
            }
        }
    }
}

// Bottom-row buttons (Bluetooth, pause): distance from the edges, size of an IconButton, gap between them.
private const val BUTTON_EDGE_DP = 16
private const val BUTTON_SIZE_DP = 48
private const val BUTTON_GAP_DP = 4

@Composable
private fun BoxScope.BluetoothToggleIcon(device: MutableState<MicrophoneDeviceState>? = null) {
    FakeToast(modifier = Modifier.align(Alignment.BottomCenter).offset(y = (-16).dp),
        message = if(device?.value?.bluetoothActive == true) {
            stringResource(R.string.using_bluetooth_mic, device.value.deviceName)
        } else if(device?.value?.bluetoothAvailable == true || device?.value?.bluetoothPreferredByUser == true) {
            stringResource(R.string.using_built_in_mic, device.value.deviceName)
        } else {
            null
        }
    )

    if(device?.value?.bluetoothAvailable == true) {
        val bluetoothColor = MaterialTheme.colorScheme.primary
        val iconColor = if(device.value.bluetoothActive) {
            MaterialTheme.colorScheme.onPrimary
        } else {
            MaterialTheme.colorScheme.onSurface
        }

        IconButton(modifier = Modifier
            .align(Alignment.BottomEnd)
            .offset(x = (-BUTTON_EDGE_DP).dp, y = (-BUTTON_EDGE_DP).dp)
            .drawBehind {
                val radius = size.height / 4.0f
                drawRoundRect(
                    bluetoothColor,
                    topLeft = Offset(size.width * 0.1f, size.height * 0.05f),
                    size = Size(size.width * 0.8f, size.height * 0.9f),
                    cornerRadius = CornerRadius(radius, radius),
                    style = if (device.value.bluetoothActive) {
                        Fill
                    } else {
                        Stroke(width = 4.0f)
                    }
                )
            }
            .clearAndSetSemantics {
                this.text = AnnotatedString("Use bluetooth mic")
                this.role = Role.Switch
                this.toggleableState = ToggleableState(device.value.bluetoothActive)
            },
            onClick = {
                device.value.setBluetooth(!device.value.bluetoothActive)
            },
        ) {
            Icon(
                painter = painterResource(id = R.drawable.bluetooth),
                contentDescription = null,
                tint = iconColor
            )
        }
    }
}

@Composable
fun InnerRecognize(
    magnitude: MutableFloatState = mutableFloatStateOf(0.5f),
    state: MutableState<MagnitudeState> = mutableStateOf(MagnitudeState.MIC_MAY_BE_BLOCKED),
    device: MutableState<MicrophoneDeviceState>? = null,
    partialText: String? = "",
    paused: Boolean = false,
    onTogglePause: (() -> Unit)? = null,
    extraText: String = "",
    pauseOnRight: Boolean = true
) {
    Box(modifier = Modifier, contentAlignment = Alignment.Center) {
        AnimatedRecognizeCircle(magnitude = magnitude)

        Icon(
            painter = painterResource(R.drawable.mic_2_),
            contentDescription = stringResource(R.string.stop_recording),
            modifier = Modifier.size(48.dp),
            tint = MaterialTheme.colorScheme.onPrimaryContainer
        )

        val baseText = when {
            paused -> stringResource(R.string.lynx_paused)
            state.value == MagnitudeState.NOT_TALKED_YET -> stringResource(R.string.try_saying_something)
            state.value == MagnitudeState.MIC_MAY_BE_BLOCKED -> stringResource(R.string.no_audio_detected_is_your_microphone_blocked)
            else -> stringResource(R.string.listening)
        }
        val text = if (extraText.isNotEmpty()) baseText + "\n" + extraText else baseText

        if(partialText?.isNotEmpty() == true) {
            RecognizePartialText(partialText, modifier = Modifier.offset(x = 0.dp, y = 64.dp))
        } else {
            Text(
                text,
                modifier = Modifier
                    .fillMaxWidth()
                    .offset(x = 0.dp, y = 48.dp),
                textAlign = TextAlign.Center,
                color = MaterialTheme.colorScheme.onSurface
            )
        }

        BluetoothToggleIcon(device)

        if (onTogglePause != null) PauseResumeButton(paused, onTogglePause, pauseOnRight, device?.value?.bluetoothAvailable == true)
    }
}

@Composable
private fun BoxScope.PauseResumeButton(paused: Boolean, onToggle: () -> Unit, right: Boolean, bluetoothButtonShown: Boolean) {
    val tint = MaterialTheme.colorScheme.onSurface
    val description = stringResource(if (paused) R.string.lynx_resume_recording else R.string.lynx_pause_recording)
    IconButton(
        onClick = onToggle,
        modifier = Modifier
            .align(if (right) Alignment.BottomEnd else Alignment.BottomStart)
            // Same row and size (48 dp) as the Bluetooth button, so both are vertically centred on one line.
            // Right: directly left of the Bluetooth button (4 dp apart), or in its place when it is not shown.
            // Left: mirrored, at the Bluetooth button's distance from the edge.
            .offset(
                x = if (right) -(BUTTON_EDGE_DP + (if (bluetoothButtonShown) BUTTON_SIZE_DP + BUTTON_GAP_DP else 0)).dp else BUTTON_EDGE_DP.dp,
                y = (-BUTTON_EDGE_DP).dp
            )
            .semantics { contentDescription = description }
    ) {
        Canvas(Modifier.size(22.dp)) {
            if (paused) {
                val triangle = Path().apply {
                    moveTo(size.width * 0.15f, 0f)
                    lineTo(size.width, size.height / 2f)
                    lineTo(size.width * 0.15f, size.height)
                    close()
                }
                drawPath(triangle, tint)
            } else {
                val barWidth = size.width * 0.28f
                drawRect(tint, topLeft = Offset(size.width * 0.12f, 0f), size = Size(barWidth, size.height))
                drawRect(tint, topLeft = Offset(size.width * 0.60f, 0f), size = Size(barWidth, size.height))
            }
        }
    }
}

/** Fork: spinner driven by frame time, so it also moves when the system animation scale is 0. */
@Composable
fun LynxSpinner(color: Color, modifier: Modifier = Modifier, diameter: Dp = 40.dp) {
    var angle by remember { mutableFloatStateOf(0f) }
    LaunchedEffect(Unit) {
        var last = withFrameNanos { it }
        while (true) {
            val now = withFrameNanos { it }
            angle = (angle + (now - last) / 1_000_000f * 0.36f) % 360f
            last = now
        }
    }
    Canvas(modifier.size(diameter)) {
        val stroke = 4.dp.toPx()
        drawArc(
            color = color,
            startAngle = angle,
            sweepAngle = 270f,
            useCenter = false,
            topLeft = Offset(stroke / 2f, stroke / 2f),
            size = Size(size.width - stroke, size.height - stroke),
            style = Stroke(width = stroke, cap = StrokeCap.Round)
        )
    }
}


@Composable
private fun RecognizePartialText(partialText: String, modifier: Modifier = Modifier) {
    val color = contentColorFor(MaterialTheme.colorScheme.surfaceContainerLow)
    val style = Typography.bodyMedium.copy(color = color)
    val lineHeight = style.lineHeight


    val measurer = rememberTextMeasurer()
    val availableHeight = with(LocalDensity.current) {
        (lineHeight * 2).toDp()
    }

    Surface(
        modifier = modifier
            .padding(4.dp)
            .fillMaxWidth(),
        color = MaterialTheme.colorScheme.surfaceContainerLow,
        shape = RoundedCornerShape(8.dp)
    ) {
        Canvas(Modifier.fillMaxWidth().padding(8.dp).height(availableHeight)) {
            val measurement = measurer.measure(partialText, style, constraints = Constraints(
                maxWidth = size.width.roundToInt()
            ))

            val line0 = if(measurement.lineCount >= 2) {
                val start = measurement.getLineStart(measurement.lineCount - 2)
                val end = measurement.getLineEnd(measurement.lineCount - 2)
                partialText.substring(start, end)
            } else ""

            val line1 = if(measurement.lineCount >= 1) {
                val start = measurement.getLineStart(measurement.lineCount - 1)
                val end = measurement.getLineEnd(measurement.lineCount - 1)
                partialText.substring(start, end)
            } else ""



            drawText(measurer, line0, style = style, topLeft = Offset(0.0f, 0.0f))
            drawText(measurer, line1, style = style, topLeft = Offset(0.0f, lineHeight.toPx()))
        }
    }
}

@Composable
fun RecognizeLoadingCircle(text: String = "Initializing...", partialText: String? = null) {
    Column(horizontalAlignment = Alignment.CenterHorizontally) {
        LynxSpinner(color = MaterialTheme.colorScheme.primary)
        Spacer(modifier = Modifier.height(8.dp))
        if(partialText?.isNotEmpty() == true) {
            RecognizePartialText(partialText)
        } else {
            Text(text)
        }
    }
}

/** Fork 1.15.0: no text came out, but the recording is still in memory: try again, with another model, or throw it away. */
@Composable
fun RecognizeNoResult(
    failed: Boolean,
    seconds: Int,
    models: List<Pair<String, String>>,   // id, name of other models that have a file
    onRetry: () -> Unit,
    onRetryWith: (String) -> Unit,
    onDiscard: () -> Unit,
) {
    Column(
        Modifier.fillMaxWidth().heightIn(max = 340.dp).verticalScroll(rememberScrollState()).padding(horizontal = 16.dp, vertical = 4.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        Text(
            stringResource(if (failed) R.string.lynx_no_result_failed else R.string.lynx_no_result_empty),
            style = Typography.titleMedium, color = MaterialTheme.colorScheme.onSurface, textAlign = TextAlign.Center,
        )
        Text(
            stringResource(R.string.lynx_no_result_kept, "%d:%02d".format(seconds / 60, seconds % 60)),
            style = Typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant, textAlign = TextAlign.Center,
            modifier = Modifier.padding(top = 4.dp, bottom = 8.dp),
        )
        Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            OutlinedButton(onClick = onDiscard) { Text(stringResource(R.string.lynx_no_result_discard)) }
            Button(onClick = onRetry) { Text(stringResource(R.string.lynx_no_result_again)) }
        }
        if (models.isNotEmpty()) {
            Text(
                stringResource(R.string.lynx_no_result_other), style = Typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(top = 12.dp, bottom = 2.dp),
            )
            for ((id, name) in models) TextButton(onClick = { onRetryWith(id) }, modifier = Modifier.height(40.dp)) { Text(name) }
        }
    }
}

@Composable
fun ColumnScope.RecognizeMicError(openSettings: () -> Unit) {
    Box(Modifier
        .fillMaxWidth()
        .clickable { openSettings() }) {
        Column(Modifier.align(Alignment.Center), horizontalAlignment = Alignment.CenterHorizontally) {
            Text(
                stringResource(R.string.grant_microphone_permission_to_use_voice_input),
                modifier = Modifier
                    .padding(8.dp, 2.dp)
                    .align(Alignment.CenterHorizontally),
                textAlign = TextAlign.Center,
                color = MaterialTheme.colorScheme.onSurface
            )
            Icon(
                Icons.Default.Settings,
                contentDescription = null,
                modifier = Modifier.size(32.dp),
                tint = MaterialTheme.colorScheme.onSurface
            )
        }
    }
}

@Composable
fun SelectLanguage(languages: Set<Language>, onSelected: (Language) -> Unit) {
    val languageItems = languages.toList()
    LazyVerticalGrid(columns = GridCells.Adaptive(minSize = 140.dp), modifier = Modifier.fillMaxWidth()) {
        items(languageItems.size) {
            Button(onClick = {
                onSelected(languageItems[it])
            }, modifier = Modifier
                .fillMaxSize()
                .padding(4.dp), colors = ButtonDefaults.buttonColors(
                containerColor = Color.Transparent,
                contentColor = MaterialTheme.colorScheme.onSurface
            )) {
                Text(languageItems[it].name,  modifier = Modifier.padding(0.dp, 16.dp), color = MaterialTheme.colorScheme.onSurface)
            }
        }
    }
}


@Preview
@Composable
private fun PreviewLoading() {
    Surface(color = MaterialTheme.colorScheme.surface) {
        RecognizeLoadingCircle("Loading...")
    }
}

@Preview
@Composable
private fun PreviewPartialDecodeOffline() {
    Surface(color = MaterialTheme.colorScheme.surface) {
        RecognizeLoadingCircle("Decoding...", "My name is Manousos Oviedo. I am not one of them. I wish to save the world.")
    }
}

@Preview
@Composable
private fun PreviewRecord() {
    Surface(color = MaterialTheme.colorScheme.surface) {
        InnerRecognize()
    }
}

@Preview
@Composable
private fun PreviewRecordStreamingDecode() {
    Surface(color = MaterialTheme.colorScheme.surface) {
        InnerRecognize(partialText = "My name is Manousos Oviedo. I am not one of them. I wish to save the world.")
    }
}
