package org.futo.voiceinput.shared.ui
// copy of the data class in ui/RecognizeViews.kt (that file is Compose-only)
data class MicrophoneDeviceState(
    val bluetoothAvailable: Boolean,
    val bluetoothActive: Boolean,
    val bluetoothPreferredByUser: Boolean,
    val setBluetooth: (Boolean) -> Unit,
    val deviceName: String
)
