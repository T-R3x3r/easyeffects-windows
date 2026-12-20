// SPDX-License-Identifier: GPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import org.kde.kirigami as Kirigami
import ee.ui

Kirigami.Action {
    required property var backend
    displayHint: Kirigami.DisplayHint.KeepVisible
    text: i18n("Show native window")
    icon.name: "window-duplicate-symbolic"
    visible: Qt.platform.os !== "windows" || (backend?.nativeEditorAvailable ?? false)
    enabled: DbMain.showNativePluginUi
    checkable: true
    checked: !backend ? false : Qt.platform.os === "windows" ? backend.nativeEditorOpen : backend.hasNativeUi()
    onTriggered: {
        if (checked)
            backend.showNativeUi();
        else
            backend.closeNativeUi();
    }
}
