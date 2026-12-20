// SPDX-License-Identifier: GPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import QtQuick.Dialogs as Dialogs
import org.kde.kirigami as Kirigami
import ee.ui

Kirigami.ScrollablePage {
    id: page
    objectName: "audioRouting"
    property int initialTab: 0
    title: i18n("Audio routing")

    function goBack(): void {
        DbMain.visiblePage = tabs.currentIndex === 1 ? 1 : 0;
    }

    component Note: Controls.Label {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        color: Kirigami.Theme.disabledTextColor
        textFormat: Text.PlainText
    }

    component Picker: Controls.ComboBox {
        id: picker

        required property string label
        required property var devices
        required property string selected
        required property string placeholder
        signal chosen(string device)

        Layout.fillWidth: true
        Layout.preferredWidth: Kirigami.Units.gridUnit * 22
        Kirigami.FormData.label: label
        Accessible.name: label
        textRole: "label"
        valueRole: "id"
        model: [{ "id": "", "label": placeholder }].concat(devices)
        currentIndex: model.findIndex(item => item.id === selected)
        displayText: currentIndex < 0 ? i18n("Device disconnected") : currentText
        onActivated: index => chosen(model[index].id)
        Controls.ToolTip.text: displayText
        Controls.ToolTip.visible: hovered && displayText.length > 35
    }

    component DefaultChoice: RowLayout {
        id: choice
        required property bool recording
        readonly property var cable: recording ? PwManager.recordingCable : PwManager.playbackCable
        readonly property bool inUse: recording ? PwManager.temporaryRecording : PwManager.temporaryPlayback
        readonly property bool followsDefault: recording ? DbStreamInputs.useDefaultInputDevice : DbStreamOutputs.useDefaultOutputDevice

        Layout.fillWidth: true
        visible: inUse || !!cable.id
        Controls.Button {
            icon.name: choice.inUse ? "edit-undo-symbolic" : "audio-card-symbolic"
            text: choice.inUse ? i18n("Restore Windows default") : i18n("Use for Windows apps…")
            enabled: choice.inUse || !choice.followsDefault
            onClicked: {
                if (choice.inUse) {
                    PwManager.restoreDefault(choice.recording);
                } else {
                    defaultDialog.recording = choice.recording;
                    defaultDialog.deviceId = choice.cable.id;
                    defaultDialog.deviceLabel = choice.cable.label;
                    includeCalls.checked = false;
                    defaultDialog.open();
                }
            }
        }
        Note {
            text: {
                if (choice.inUse)
                    return i18n("Temporary Windows default. Stop the route to restore your previous device.");
                if (choice.followsDefault)
                    return choice.recording ? i18n("Select a specific microphone first.") : i18n("Select a specific device under Listen on first.");
                return i18n("Route apps that follow the Windows default through this cable.");
            }
        }
    }

    Controls.Dialog {
        id: defaultDialog
        objectName: "defaultDialog"
        property bool recording: false
        property string deviceId
        property string deviceLabel
        parent: Controls.Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(540, parent.width - Kirigami.Units.gridUnit * 2)
        modal: true
        title: recording ? i18n("Change the Windows microphone?") : i18n("Change the Windows output?")
        standardButtons: Controls.Dialog.Cancel
        contentItem: ColumnLayout {
            spacing: Kirigami.Units.largeSpacing
            Controls.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                text: defaultDialog.recording
                    ? i18n("Apps using the default microphone will receive processed audio from %1. This can include desktop audio if sharing is enabled.", defaultDialog.deviceLabel)
                    : i18n("Apps using the default output will play through %1. Keep Easy Effects running to hear them.", defaultDialog.deviceLabel)
            }
            Controls.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: i18n("When this route stops or Easy Effects quits, it will try to restore your previous devices. If a device disconnects, check Windows Sound settings. This choice lasts for this session only.")
            }
            Controls.CheckBox {
                id: includeCalls
                text: i18n("Also change the default for calls")
            }
            Controls.Button {
                objectName: "confirmDefault"
                text: i18n("Change Windows default")
                onClicked: {
                    defaultDialog.close();
                    PwManager.switchDefault(defaultDialog.recording, defaultDialog.deviceId, includeCalls.checked);
                }
            }
        }
    }

    Controls.Dialog {
        id: cableHelp
        objectName: "cableHelp"
        parent: Controls.Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(540, parent.width - Kirigami.Units.gridUnit * 2)
        modal: true
        title: i18n("Set up a virtual cable")
        standardButtons: Controls.Dialog.Close
        contentItem: ColumnLayout {
            spacing: Kirigami.Units.largeSpacing
            Controls.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: i18n("VB-CABLE by VB-Audio is an optional device driver. Use it to process desktop audio with one set of speakers or to send processed audio to a recording app.")
            }
            Controls.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: i18n("Extract the entire VB-CABLE ZIP. Run VBCABLE_Setup_x64.exe as administrator, follow its instructions and restart Windows. Then select your physical headphones or speakers under Listen on.")
            }
            Controls.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: i18n("VB-CABLE is donationware from www.vb-cable.com. You can support VB-Audio with a donation or license purchase.")
            }
            RowLayout {
                Controls.Button {
                    visible: PwManager.cablePackage.toString().length > 0
                    text: i18n("Open VB-CABLE ZIP")
                    icon.name: "archive-extract"
                    onClicked: Qt.openUrlExternally(PwManager.cablePackage)
                }
                Controls.Button {
                    text: i18n("VB-Audio website")
                    icon.name: "internet-services"
                    onClicked: Qt.openUrlExternally("https://vb-audio.com/Cable/")
                }
            }
        }
    }

    Dialogs.FileDialog {
        id: fileDialog
        title: i18n("Play through output effects")
        nameFilters: [i18n("Audio files (*.wav *.flac *.mp3)"), i18n("All files (*)")]
        onAccepted: PwManager.playFile(selectedFile)
    }

    ColumnLayout {
        width: page.availableWidth
        spacing: Kirigami.Units.largeSpacing

        RowLayout {
            Layout.fillWidth: true
            Kirigami.Icon {
                source: "audio-card-symbolic"
                Layout.preferredWidth: Kirigami.Units.iconSizes.medium
                Layout.preferredHeight: width
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                Kirigami.Heading {
                    level: 2
                    text: i18n("Windows audio")
                }
                Controls.Label {
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    text: PwManager.status
                    textFormat: Text.PlainText
                    color: PwManager.running ? Kirigami.Theme.positiveTextColor : Kirigami.Theme.disabledTextColor
                }
            }
            Controls.ToolButton {
                text: i18n("Refresh")
                icon.name: "view-refresh-symbolic"
                display: page.width < 600 ? Controls.ToolButton.IconOnly : Controls.ToolButton.TextBesideIcon
                onClicked: PwManager.refresh()
                Controls.ToolTip.visible: hovered
                Controls.ToolTip.text: text
            }
            Controls.Button {
                icon.name: "media-playback-stop-symbolic"
                text: i18n("Stop all")
                enabled: PwManager.running || PwManager.error.length > 0
                onClicked: PwManager.stopAll()
            }
        }

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: PwManager.error.length > 0
            text: PwManager.error
            type: Kirigami.MessageType.Error
        }

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: PwManager.sidechainWarning.length > 0
            text: PwManager.sidechainWarning
            type: Kirigami.MessageType.Warning
        }

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: PwManager.defaultWarning.length > 0
            text: PwManager.defaultWarning
            type: Kirigami.MessageType.Warning
            actions: [
                Kirigami.Action {
                    text: i18n("Sound settings")
                    onTriggered: Qt.openUrlExternally("ms-settings:sound")
                }
            ]
        }

        Controls.TabBar {
            id: tabs
            objectName: "routingTabs"
            currentIndex: page.initialTab
            Layout.fillWidth: true
            Controls.TabButton { text: i18n("Playback") }
            Controls.TabButton { objectName: "microphoneTab"; text: i18n("Microphone") }
            Controls.TabButton { objectName: "signalTab"; text: i18n("Test signal") }
        }

        Controls.Frame {
            Layout.fillWidth: true
            visible: tabs.currentIndex !== 1

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.largeSpacing
                Kirigami.FormLayout {
                    Layout.fillWidth: true
                    Picker {
                        id: destination
                        objectName: "playbackDevice"
                        label: i18n("Listen on")
                        devices: PwManager.playbackDevices
                        placeholder: i18n("Windows default playback device")
                        selected: DbStreamOutputs.useDefaultOutputDevice ? "" : DbStreamOutputs.outputDevice
                        onChosen: device => {
                            DbStreamOutputs.useDefaultOutputDevice = !device;
                            if (device)
                                DbStreamOutputs.outputDevice = device;
                        }
                    }
                    Picker {
                        objectName: "captureDevice"
                        visible: tabs.currentIndex === 0
                        label: i18n("Capture from")
                        devices: PwManager.sources
                        placeholder: i18n("Choose a separate device")
                        selected: PwManager.feed
                        onChosen: device => PwManager.feed = device
                    }
                    Controls.Button {
                        visible: tabs.currentIndex === 0 && PwManager.suggestedCable.length > 0 && !PwManager.feed.length
                        text: i18n("Use detected virtual cable")
                        icon.name: "audio-card-symbolic"
                        onClicked: PwManager.feed = PwManager.suggestedCable
                    }
                    Controls.Switch {
                        objectName: "playbackSwitch"
                        visible: tabs.currentIndex === 0
                        text: i18n("Process playback")
                        checked: PwManager.playback
                        enabled: PwManager.feed.length > 0 || checked
                        onToggled: PwManager.playback = checked
                    }
                }
                DefaultChoice {
                    recording: false
                    visible: tabs.currentIndex === 0 && (inUse || !!cable.id)
                }
                Note {
                    visible: tabs.currentIndex === 0 && !PwManager.temporaryPlayback
                    text: PwManager.feed.length
                        ? i18n("Choose a player in Volume Mixer or use Sound settings to set a default. Select physical speakers or headphones under Listen on.")
                        : i18n("Capture a spare output or virtual cable and listen on your headphones or speakers. The original sound also plays on the capture device.")
                }
                RowLayout {
                    visible: tabs.currentIndex === 0
                    Layout.fillWidth: true
                    Controls.Button {
                        icon.name: "audio-volume-high-symbolic"
                        text: i18n("Volume Mixer")
                        onClicked: Qt.openUrlExternally("ms-settings:apps-volume")
                    }
                    Controls.Button {
                        icon.name: "settings-configure"
                        text: i18n("Sound settings")
                        onClicked: Qt.openUrlExternally("ms-settings:sound")
                    }
                    Item { Layout.fillWidth: true }
                    Controls.Button {
                        icon.name: "audio-speakers-symbolic"
                        text: i18n("Output effects")
                        onClicked: {
                            DbStreamOutputs.visiblePage = 1;
                            DbMain.visiblePage = 0;
                        }
                    }
                }
            }
        }

        Controls.Frame {
            Layout.fillWidth: true
            visible: tabs.currentIndex === 0
            contentItem: ColumnLayout {
                Kirigami.Heading {
                    text: i18n("Try a local file")
                    level: 3
                }
                Note {
                    text: PwManager.fileName || i18n("Preview your output effects with a WAV, MP3 or FLAC file. No extra device is needed.")
                }
                RowLayout {
                    Controls.Button {
                        icon.name: "document-open-symbolic"
                        text: i18n("Open audio")
                        onClicked: fileDialog.open()
                    }
                    Controls.Button {
                        icon.name: "media-playback-stop-symbolic"
                        text: i18n("Stop file")
                        visible: PwManager.fileName.length > 0
                        onClicked: PwManager.stopFile()
                    }
                }
            }
        }

        Controls.Frame {
            Layout.fillWidth: true
            visible: tabs.currentIndex === 1
            contentItem: ColumnLayout {
                spacing: Kirigami.Units.largeSpacing
                Kirigami.FormLayout {
                    Layout.fillWidth: true
                    Picker {
                        objectName: "microphoneDevice"
                        label: i18n("Microphone")
                        devices: PwManager.recordingDevices
                        placeholder: i18n("Windows default recording device")
                        selected: DbStreamInputs.useDefaultInputDevice ? "" : DbStreamInputs.inputDevice
                        onChosen: device => {
                            DbStreamInputs.useDefaultInputDevice = !device;
                            if (device)
                                DbStreamInputs.inputDevice = device;
                        }
                    }
                    Picker {
                        label: i18n("Send audio to")
                        devices: PwManager.playbackDevices
                        placeholder: i18n("Meters and monitoring only")
                        selected: PwManager.sendTo
                        onChosen: device => PwManager.sendTo = device
                    }
                    Picker {
                        label: i18n("Apps record from")
                        visible: PwManager.sendTo.length > 0
                        devices: PwManager.recordingDevices
                        placeholder: i18n("Choose in each recording app")
                        selected: PwManager.micReturn
                        onChosen: device => PwManager.micReturn = device
                    }
                    Controls.Switch {
                        objectName: "microphoneSwitch"
                        text: i18n("Process microphone")
                        checked: PwManager.microphone
                        onToggled: PwManager.microphone = checked
                    }
                    Controls.CheckBox {
                        text: i18n("Monitor with headphones")
                        enabled: PwManager.microphone || checked
                        checked: DbStreamInputs.listenToMic
                        onToggled: DbStreamInputs.listenToMic = checked
                    }
                    Controls.Slider {
                        Kirigami.FormData.label: i18n("Monitor volume")
                        Accessible.name: Kirigami.FormData.label
                        visible: DbStreamInputs.listenToMic
                        from: 0
                        to: 1
                        value: DbStreamInputs.listenToMicVolume
                        onMoved: DbStreamInputs.listenToMicVolume = value
                    }
                    Controls.CheckBox {
                        text: i18n("Include processed playback")
                        visible: PwManager.sendTo.length > 0
                        checked: DbStreamOutputs.linkToVirtualSource
                        onToggled: DbStreamOutputs.linkToVirtualSource = checked
                    }
                }
                DefaultChoice { recording: true }
                Note {
                    text: i18n("For a recording app, send the processed mic to the playback end of a virtual cable. Select its recording end as the app's microphone. Use a separate cable for playback processing. Monitor only with headphones to prevent feedback.")
                }
                Controls.Button {
                    Layout.alignment: Qt.AlignRight
                    icon.name: "audio-input-microphone-symbolic"
                    text: i18n("Input effects")
                    onClicked: {
                        DbStreamInputs.visiblePage = 1;
                        DbMain.visiblePage = 1;
                    }
                }
            }
        }

        Controls.Frame {
            Layout.fillWidth: true
            visible: tabs.currentIndex === 2
            contentItem: ColumnLayout {
                Note {
                    text: i18n("Lower your volume before starting. The signal passes through the output effects.")
                }
                Kirigami.FormLayout {
                    Layout.fillWidth: true
                    Controls.ComboBox {
                        Kirigami.FormData.label: i18n("Signal")
                        Accessible.name: Kirigami.FormData.label
                        model: [i18n("Sine wave"), i18n("White noise"), i18n("Pink noise"), i18n("Silence")]
                        currentIndex: DbTestSignals.signalType
                        onActivated: index => DbTestSignals.signalType = index
                    }
                    Controls.ComboBox {
                        Kirigami.FormData.label: i18n("Channels")
                        Accessible.name: Kirigami.FormData.label
                        model: [i18n("Left"), i18n("Right"), i18n("Both")]
                        currentIndex: DbTestSignals.channels
                        onActivated: index => DbTestSignals.channels = index
                    }
                    Controls.SpinBox {
                        Kirigami.FormData.label: i18n("Frequency (Hz)")
                        Accessible.name: Kirigami.FormData.label
                        enabled: DbTestSignals.signalType === 0
                        editable: true
                        from: 10
                        to: 22000
                        value: DbTestSignals.frequency
                        onValueModified: DbTestSignals.frequency = value
                    }
                    Controls.Switch {
                        objectName: "testSignalSwitch"
                        text: i18n("Play test signal")
                        checked: DbTestSignals.enable
                        enabled: !TestTone.testing
                        onToggled: DbTestSignals.enable = checked
                    }
                }
            }
        }

        Note {
            visible: tabs.currentIndex === 0
            text: i18n("With one playback device, use a virtual cable. Send apps to CABLE Input, capture CABLE Output and listen on your regular speakers.")
        }

        Controls.CheckBox {
            visible: tabs.currentIndex !== 2
            text: i18n("Allow effects to open additional sidechain inputs")
            checked: PwManager.allowSidechains
            onToggled: PwManager.allowSidechains = checked
            Controls.ToolTip.text: i18n("External detectors can use recording devices selected in effects and presets.")
            Controls.ToolTip.visible: hovered
        }

        RowLayout {
            Layout.fillWidth: true
            Controls.CheckBox {
                text: i18n("Resume routes on startup")
                checked: PwManager.resumeRoutes
                onToggled: PwManager.resumeRoutes = checked
            }
            Item { Layout.fillWidth: true }
            Controls.ToolButton {
                icon.name: "internet-services"
                text: i18n("Set up a virtual cable")
                visible: tabs.currentIndex !== 2
                onClicked: cableHelp.open()
            }
        }
    }
}
