import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window

// Updates overlay: dim scrim + centred card. Lists third-party plugins that are
// git checkouts and behind their remote (the same HEAD vs FETCH_HEAD check that
// `omarchy plugin update` does), the app's own update check, and drives
// Update all / per-row Update through the `updates` context object.
Item {
    id: dlg
    objectName: "updatesDialog"

    property bool opened: false
    property var returnFocus: null

    visible: opened
    z: 400
    focus: opened

    function open() {
        opened = true;
        returnFocus = Window.activeFocusItem;
        forceActiveFocus();
        // 第一次打开且还没查过：顺手查一次（git fetch 在 worker 线程，不阻塞）。
        if (!updates.checking && updates.lastChecked.length === 0)
            updates.checkNow();
    }
    function close() {
        opened = false;
        var back = returnFocus;
        returnFocus = null;
        if (back && back.visible)
            back.forceActiveFocus();
    }

    function shortRev(r) {
        return r && r.length > 0 ? String(r).substring(0, 7) : "—";
    }
    function pluginState(item) {
        if (!item.tracked)
            return qsTr("Not tracked");
        if (item.available)
            return qsTr("Update available");
        if (item.checked)
            return qsTr("Up to date");
        return qsTr("Check failed");
    }
    function pluginStateColor(item) {
        if (!item.tracked)
            return theme.colors.fgDim;
        if (item.available)
            return theme.colors.accent;
        if (item.checked)
            return theme.colors.ok;
        return theme.colors.warn;
    }
    function hasUntracked() {
        var list = updates.pluginUpdates || [];
        for (var i = 0; i < list.length; ++i) {
            if (!list[i].tracked)
                return true;
        }
        return false;
    }

    Keys.onPressed: function(event) {
        if (event.key === Qt.Key_Escape) {
            dlg.close();
            event.accepted = true;
        }
    }

    component Btn: Rectangle {
        id: b
        property string label: ""
        property bool primary: false
        property bool small: false
        signal clicked()
        implicitWidth: bLabel.implicitWidth + (b.small ? 20 : 30)
        implicitHeight: theme.textSize + (b.small ? 14 : 22)
        radius: Math.min(4, theme.radius)
        color: b.primary ? (bMouse.containsMouse ? theme.colors.accentHover : theme.colors.accent)
                         : (bMouse.containsMouse ? theme.colors.cardHover : theme.colors.chip)
        border.width: 1
        border.color: b.primary ? theme.colors.accent : theme.colors.border
        opacity: b.enabled ? 1 : 0.45
        Text {
            id: bLabel
            anchors.centerIn: parent
            text: b.label
            color: b.primary ? theme.colors.accentText : theme.colors.fg
            font.pixelSize: theme.textSize
        }
        MouseArea {
            id: bMouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            enabled: b.enabled
            onClicked: b.clicked()
        }
    }

    component Hint: Text {
        color: theme.colors.fgMuted
        font.pixelSize: Math.max(9, theme.textSize - 1)
        wrapMode: Text.WordWrap
    }

    component Section: Rectangle {
        id: sec
        property string title: ""
        default property alias contentData: body.data
        Layout.fillWidth: true
        implicitHeight: body.implicitHeight + 28
        radius: theme.radius
        color: theme.colors.card
        border.width: 1
        border.color: theme.colors.border
        ColumnLayout {
            id: body
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 14
            spacing: 8
            Text {
                Layout.fillWidth: true
                visible: sec.title.length > 0
                text: sec.title
                color: theme.colors.fg
                font.pixelSize: theme.textSize + 1
                font.bold: true
            }
        }
    }

    // ---------------------------------------------------------------- scrim
    Rectangle {
        anchors.fill: parent
        color: theme.colors.bg
        opacity: 0.72
        MouseArea {
            anchors.fill: parent
            cursorShape: Qt.PointingHandCursor
            onClicked: dlg.close()
        }
    }

    // ----------------------------------------------------------------- card
    Rectangle {
        anchors.centerIn: parent
        width: Math.min(parent.width - 64, 620)
        height: Math.min(parent.height - 72, 760)
        radius: theme.radius
        color: theme.colors.bgAlt
        border.width: 1
        border.color: theme.colors.borderStrong

        MouseArea { anchors.fill: parent }

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 22
            spacing: 0

            // header
            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                Text {
                    text: qsTr("Updates")
                    color: theme.colors.fg
                    font.pixelSize: theme.textSize + 6
                    font.bold: true
                }
                Spinner {
                    visible: updates.checking
                    running: updates.checking
                    glyphSize: theme.textSize + 4
                    color: theme.colors.accent
                }
                Item { Layout.fillWidth: true }
                Btn {
                    label: updates.checking ? qsTr("Checking…") : qsTr("Check now")
                    enabled: !updates.checking
                    onClicked: updates.checkNow()
                }
                Rectangle {
                    width: 30
                    height: 30
                    radius: Math.min(4, theme.radius)
                    color: updatesCloseMouse.containsMouse ? theme.colors.cardHover : "transparent"
                    Text {
                        anchors.centerIn: parent
                        text: "✕"
                        color: updatesCloseMouse.containsMouse ? theme.colors.fg : theme.colors.fgMuted
                        font.pixelSize: theme.textSize + 1
                    }
                    MouseArea {
                        id: updatesCloseMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: dlg.close()
                    }
                }
            }

            Text {
                Layout.fillWidth: true
                Layout.topMargin: 4
                text: updates.lastChecked.length > 0 ? qsTr("Last checked: %1").arg(updates.lastChecked)
                                                     : qsTr("Not checked yet")
                color: theme.colors.fgMuted
                font.pixelSize: Math.max(9, theme.textSize - 1)
            }
            Text {
                Layout.fillWidth: true
                visible: updates.error.length > 0
                wrapMode: Text.WordWrap
                text: updates.error
                color: theme.colors.warn
                font.pixelSize: Math.max(9, theme.textSize - 1)
            }

            // body
            Flickable {
                id: flick
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.topMargin: 12
                contentWidth: width
                contentHeight: content.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: SlimScrollBar { }

                ColumnLayout {
                    id: content
                    width: flick.width - 10
                    spacing: 12

                    // ---- Plugins -------------------------------------------
                    Section {
                        title: qsTr("Plugins")

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            visible: updates.updating
                            Spinner {
                                running: updates.updating
                                glyphSize: theme.textSize + 2
                                color: theme.colors.accent
                            }
                            Text {
                                Layout.fillWidth: true
                                text: qsTr("Updating %1 (%2 of %3)…")
                                      .arg(updates.updateCurrent)
                                      .arg(Math.min(updates.updateDone + 1, Math.max(1, updates.updateTotal)))
                                      .arg(updates.updateTotal)
                                color: theme.colors.fg
                                font.pixelSize: theme.textSize
                                elide: Text.ElideRight
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Text {
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                text: updates.pluginUpdatesCount > 0
                                      ? qsTr("%1 plugin update(s) available. Updates run through `omarchy plugin update <id> --yes`, one at a time.")
                                        .arg(updates.pluginUpdatesCount)
                                      : (updates.checking ? qsTr("Checking installed plugins…")
                                                          : (updates.lastChecked.length > 0
                                                             ? qsTr("All git-managed plugins are up to date.")
                                                             : qsTr("Installed plugins under ~/.config/omarchy/plugins are compared with their git remote.")))
                                color: theme.colors.fgMuted
                                font.pixelSize: Math.max(9, theme.textSize - 1)
                            }
                            Btn {
                                primary: true
                                label: qsTr("Update all (%1)").arg(updates.pluginUpdatesCount)
                                visible: updates.pluginUpdatesCount > 0
                                enabled: !updates.updating && !installer.busy
                                onClicked: updates.updateAll()
                            }
                        }

                        Repeater {
                            model: updates.pluginUpdates
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 10
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 1
                                    Text {
                                        Layout.fillWidth: true
                                        text: modelData.name || modelData.id
                                        color: theme.colors.fg
                                        font.pixelSize: theme.textSize
                                        font.bold: true
                                        elide: Text.ElideRight
                                    }
                                    Text {
                                        Layout.fillWidth: true
                                        text: modelData.id + (modelData.version ? " · " + modelData.version : "")
                                              + (modelData.tracked ? " · " + dlg.shortRev(modelData.localRev) + " → " + dlg.shortRev(modelData.remoteRev) : "")
                                        color: theme.colors.fgDim
                                        font.pixelSize: Math.max(9, theme.textSize - 1)
                                        elide: Text.ElideRight
                                    }
                                    Text {
                                        Layout.fillWidth: true
                                        visible: modelData.tracked && !modelData.checked && modelData.error.length > 0
                                        text: modelData.error
                                        color: theme.colors.warn
                                        font.pixelSize: Math.max(9, theme.textSize - 2)
                                        elide: Text.ElideRight
                                    }
                                }
                                Text {
                                    text: dlg.pluginState(modelData)
                                    color: dlg.pluginStateColor(modelData)
                                    font.pixelSize: Math.max(9, theme.textSize - 1)
                                    font.bold: modelData.available
                                }
                                Btn {
                                    small: true
                                    label: (updates.updating && updates.updateCurrent === modelData.id) ? qsTr("Updating…")
                                                                                                        : qsTr("Update")
                                    visible: modelData.tracked && modelData.available
                                    enabled: !updates.updating && !installer.busy
                                    onClicked: updates.updatePlugin(modelData.id)
                                }
                            }
                        }
                        Hint {
                            Layout.fillWidth: true
                            visible: updates.pluginUpdates.length === 0 && !updates.checking
                            text: qsTr("No plugin folders found in ~/.config/omarchy/plugins.")
                        }
                        Hint {
                            Layout.fillWidth: true
                            visible: dlg.hasUntracked()
                            text: qsTr("Plugins without a .git directory were installed from the signed registry; they are not tracked here and cannot be updated with `omarchy plugin update`.")
                        }
                    }

                    // ---- App -----------------------------------------------
                    Section {
                        title: qsTr("App")
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 10
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 1
                                Text {
                                    Layout.fillWidth: true
                                    text: qsTr("omart")
                                    color: theme.colors.fg
                                    font.pixelSize: theme.textSize
                                    font.bold: true
                                }
                                Text {
                                    Layout.fillWidth: true
                                    text: updates.latestAppVersion.length > 0 && updates.appUpdateAvailable
                                          ? qsTr("Installed %1 → latest %2").arg(updates.currentAppVersion()).arg(updates.latestAppVersion)
                                          : qsTr("Installed version %1").arg(updates.currentAppVersion())
                                    color: updates.appUpdateAvailable ? theme.colors.accent : theme.colors.fgDim
                                    font.pixelSize: Math.max(9, theme.textSize - 1)
                                }
                                Text {
                                    Layout.fillWidth: true
                                    text: updates.installKind === "package"
                                          ? qsTr("Installed as package %1 — updates come from omarchy update").arg(updates.installOwner)
                                          : updates.installKind === "git"
                                            ? qsTr("Git checkout: %1 — updates pull, rebuild and restart").arg(updates.installOwner)
                                            : updates.installKind === "standalone"
                                              ? qsTr("Standalone binary in %1").arg(updates.installOwner)
                                              : qsTr("Install kind unknown")
                                    color: theme.colors.fgDim
                                    font.pixelSize: Math.max(9, theme.textSize - 2)
                                    elide: Text.ElideMiddle
                                }
                            }
                            Text {
                                visible: updates.latestAppVersion.length > 0 || updates.appUpdateAvailable
                                text: updates.appUpdateAvailable
                                      ? qsTr("Update available")
                                      : (updates.appUpdateError.length > 0 ? "" : qsTr("Up to date"))
                                color: updates.appUpdateAvailable ? theme.colors.accent : theme.colors.ok
                                font.pixelSize: Math.max(9, theme.textSize - 1)
                                font.bold: updates.appUpdateAvailable
                            }
                            Btn {
                                objectName: "appUpdateButton"
                                primary: true
                                label: updates.applying
                                       ? qsTr("Updating…")
                                       : (updates.appUpdateAvailable ? updates.applyAction : qsTr("Open release page"))
                                visible: updates.appUpdateAvailable || updates.applying
                                enabled: !updates.applying
                                onClicked: {
                                    if (updates.appUpdateAvailable && updates.applyAction !== qsTr("Open release page"))
                                        updates.applyAppUpdate();
                                    else if (updates.appUpdateUrl.length > 0)
                                        settings.openUrl(updates.appUpdateUrl);
                                }
                            }
                        }
                        Hint {
                            Layout.fillWidth: true
                            visible: updates.appUpdateError.length > 0
                            text: updates.appUpdateError
                            color: theme.colors.warn
                        }
                        Hint {
                            Layout.fillWidth: true
                            visible: settings.appUpdateFeed.length === 0
                            text: qsTr("App update check is off (empty manifest URL in Settings).")
                        }
                        Hint {
                            Layout.fillWidth: true
                            visible: settings.appUpdateFeed.length > 0 && updates.appUpdateError.length === 0
                                     && updates.latestAppVersion.length === 0
                                     && (updates.checking || updates.lastChecked.length === 0)
                            text: updates.checking ? qsTr("Checking the release manifest…") : qsTr("Not checked yet.")
                        }
                        // 自身更新日志（applyAppUpdate 的步骤输出）
                        Rectangle {
                            Layout.fillWidth: true
                            visible: updates.applyLog.length > 0
                            radius: Math.min(4, theme.radius)
                            color: theme.colors.bg
                            border.width: 1
                            border.color: theme.colors.border
                            implicitHeight: Math.min(160, applyLogText.implicitHeight + 16)
                            Flickable {
                                anchors.fill: parent
                                anchors.margins: 8
                                clip: true
                                contentHeight: applyLogText.implicitHeight
                                boundsBehavior: Flickable.StopAtBounds
                                TextEdit {
                                    id: applyLogText
                                    width: parent.width
                                    readOnly: true
                                    selectByMouse: true
                                    text: updates.applyLog
                                    color: theme.colors.fgMuted
                                    font.family: Qt.platform.os === "osx" ? "Menlo" : "monospace"
                                    font.pixelSize: Math.max(9, theme.textSize - 2)
                                    wrapMode: Text.WrapAnywhere
                                }
                            }
                        }
                    }
                }
            }

            // footer
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 14
                spacing: 10
                Text {
                    Layout.fillWidth: true
                    text: (updates.pluginUpdatesCount + (updates.appUpdateAvailable ? 1 : 0)) > 0
                          ? qsTr("%1 update(s) available").arg(updates.pluginUpdatesCount + (updates.appUpdateAvailable ? 1 : 0))
                          : ""
                    color: theme.colors.fgMuted
                    font.pixelSize: Math.max(9, theme.textSize - 1)
                }
                Btn {
                    primary: true
                    label: qsTr("Close")
                    onClicked: dlg.close()
                }
            }
        }
    }
}
