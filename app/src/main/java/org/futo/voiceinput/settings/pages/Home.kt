package org.futo.voiceinput.settings.pages

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Send
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.ColorFilter
import androidx.compose.ui.graphics.drawscope.translate
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.tooling.preview.Preview
import androidx.compose.ui.unit.dp
import androidx.datastore.preferences.core.intPreferencesKey
import androidx.lifecycle.viewmodel.compose.viewModel
import androidx.navigation.NavHostController
import androidx.navigation.compose.rememberNavController
import org.futo.voiceinput.R
import org.futo.voiceinput.openURI
import org.futo.voiceinput.theme.Typography
import org.futo.voiceinput.BuildConfig
import org.futo.voiceinput.settings.ConditionalModelUpdate
import org.futo.voiceinput.settings.KeyboardVoiceInputConfigState
import org.futo.voiceinput.settings.NavigationItem
import org.futo.voiceinput.settings.NavigationItemStyle
import org.futo.voiceinput.settings.ScreenTitle
import org.futo.voiceinput.settings.SettingItem
import org.futo.voiceinput.settings.SettingsKey
import org.futo.voiceinput.settings.SettingsRootList
import org.futo.voiceinput.settings.SettingsViewModel
import org.futo.voiceinput.settings.Tip
import org.futo.voiceinput.settings.TipKind
import org.futo.voiceinput.settings.useDataStore
import org.futo.voiceinput.settings.useDefaultIME
import org.futo.voiceinput.settings.useIsConfiguredInFUTOKeyboard


@Composable
fun ShareFeedbackOption(title: String = stringResource(R.string.send_feedback)) {
    val context = LocalContext.current
    val mailUri = "mailto:${stringResource(R.string.support_email)}"

    val color = MaterialTheme.colorScheme.onBackground.copy(alpha = 0.75f)
    val icon = painterResource(id = R.drawable.mail)
    SettingItem(title = title, onClick = {
        context.openURI(mailUri)
    }, icon = {
        Canvas(modifier = Modifier.fillMaxSize()) {
            translate(
                left = this.size.width / 2.0f - icon.intrinsicSize.width / 2.0f,
                top = this.size.height / 2.0f - icon.intrinsicSize.height / 2.0f
            ) {
                with(icon) {
                    draw(icon.intrinsicSize, colorFilter = ColorFilter.tint(color))
                }
            }
        }
    }) {
        Icon(Icons.Default.Send, contentDescription = null)
    }
}

@Composable
fun IssueTrackerOption(title: String = stringResource(R.string.issue_tracker)) {
    val context = LocalContext.current
    val mailUri = "https://github.com/lynxunov/android-voice-input/issues"

    NavigationItem(
        title = title,
        style = NavigationItemStyle.Misc,
        navigate = { context.openURI(mailUri) },
        icon = painterResource(R.drawable.alert_circle)
    )
}

@Composable
fun SettingsSeparator(text: String) {
    // 1.12.0: section header in the accent colour, aligned with the item titles (16 + 48 icon + 12)
    Text(
        text,
        style = Typography.SmallMl.copy(fontWeight = androidx.compose.ui.text.font.FontWeight.Medium),
        color = MaterialTheme.colorScheme.primary,
        modifier = Modifier.padding(start = 76.dp, end = 16.dp, top = 24.dp, bottom = 4.dp)
    )
}


@Composable
@Preview
fun HomeScreen(
    settingsViewModel: SettingsViewModel = viewModel(),
    navController: NavHostController = rememberNavController()
) {
    val defaultIME = useDefaultIME(0)
    val isSet = useIsConfiguredInFUTOKeyboard(defaultIME.value, 0, false)

    SettingsRootList {
        Spacer(modifier = Modifier.height(24.dp))
        ScreenTitle(stringResource(R.string.futo_voice_input_settings))
        Text(
            stringResource(R.string.lynx_version, BuildConfig.VERSION_NAME),
            style = Typography.Small,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.padding(start = 16.dp, end = 16.dp, bottom = 8.dp)
        )


        ConditionalModelUpdate()

        SettingsSeparator(stringResource(R.string.options))
        NavigationItem(
            title = stringResource(R.string.languages),
            subtitle = null,
            style = NavigationItemStyle.Misc,
            navigate = { navController.navigate("languages") },
            icon = painterResource(R.drawable.globe)
        )

        NavigationItem(
            title = stringResource(R.string.model),
            subtitle = modelsSubtitle(),
            style = NavigationItemStyle.Misc,
            navigate = { navController.navigate("models") },
            icon = painterResource(R.drawable.cpu)
        )

        NavigationItem(
            title = stringResource(R.string.lynx_dictionary),
            subtitle = stringResource(R.string.lynx_dictionary_home_subtitle),
            style = NavigationItemStyle.Misc,
            navigate = { navController.navigate("dictionary") },
            icon = painterResource(R.drawable.book)
        )

        NavigationItem(
            title = stringResource(R.string.input_options),
            subtitle = stringResource(R.string.lynx_input_home_subtitle),
            style = NavigationItemStyle.Misc,
            navigate = { navController.navigate("input") },
            icon = painterResource(R.drawable.shift)
        )

        SettingsSeparator(stringResource(R.string.miscellaneous))
        NavigationItem(
            title = stringResource(R.string.theme),
            style = NavigationItemStyle.Misc,
            navigate = { navController.navigate("themes") },
            icon = painterResource(R.drawable.eye)
        )

        NavigationItem(
            title = stringResource(R.string.testing_menu),
            subtitle = stringResource(R.string.try_out_voice_input),
            style = NavigationItemStyle.Misc,
            navigate = { navController.navigate("testing") },
            icon = painterResource(R.drawable.edit)
        )

        NavigationItem(
            title = stringResource(R.string.advanced),
            style = NavigationItemStyle.Misc,
            navigate = { navController.navigate("advanced") },
            icon = painterResource(R.drawable.code)
        )

        // 1.13.0
        NavigationItem(
            title = stringResource(R.string.lynx_backup_title),
            subtitle = stringResource(R.string.lynx_backup_home_subtitle),
            style = NavigationItemStyle.Misc,
            navigate = { navController.navigate("backup") },
            icon = painterResource(R.drawable.archive)
        )

        SettingsSeparator(stringResource(R.string.about))
        NavigationItem(
            title = stringResource(R.string.help),
            subtitle = if(defaultIME.value.startsWith("org.futo.inputmethod.latin") && isSet.value != KeyboardVoiceInputConfigState.Set) {
                stringResource(R.string.help_futo_keyboard_title)
            } else null,
            style = NavigationItemStyle.Misc,
            navigate = { navController.navigate("help") },
            icon = painterResource(R.drawable.help_circle)
        )

        NavigationItem(
            title = stringResource(R.string.lynx_support_futo),
            style = NavigationItemStyle.Misc,
            navigate = { navController.navigate("supportFuto") },
            icon = painterResource(R.drawable.dollar_sign)
        )
        NavigationItem(
            title = stringResource(R.string.credits),
            style = NavigationItemStyle.Misc,
            navigate = { navController.navigate("credits") },
            icon = painterResource(R.drawable.users)
        )
        IssueTrackerOption()

        Spacer(modifier = Modifier.height(32.dp))

    }
}
