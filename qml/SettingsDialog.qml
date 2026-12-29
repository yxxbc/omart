import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window

// Settings overlay: dim scrim + centred card with a scrollable body.
// Self-contained: the owner only anchors it over the window and calls open() /
// close() (or sets `opened`). Every value applies live through the `settings`
// context object (SettingsStore).
Item {
    id: dlg
    objectName: "settingsDialog"

    property bool opened: false
    property var returnFocus: null
    // Snapshot of settings.dataInfo(): paths, index info, cache size, pinned keys.
    property var info: ({})

    visible: opened
    z: 400
    focus: opened

    function open() {
        opened = true;
        returnFocus = Window.activeFocusItem;
        info = settings.dataInfo();
        settings.refreshDataInfo();   // 缓存大小在后台线程重新数，算完发 dataInfoChanged
        forceActiveFocus();
    }
    function close() {
        opened = false;
        var back = returnFocus;
        returnFocus = null;
        if (back && back.visible)
            back.forceActiveFocus();
    }

    function formatBytes(n) {
        if (!n || n <= 0)
            return "0 B";
        if (n < 1024)
            return n + " B";
        if (n < 1024 * 1024)
            return (n / 1024).toFixed(1) + " KB";
        return (n / 1024 / 1024).toFixed(1) + " MB";
    }

    Keys.onPressed: function(event) {
        if (event.key === Qt.Key_Escape) {
            dlg.close();
            event.accepted = true;
        }
    }

    Connections {
        target: settings
        function onDataInfoChanged() {
            if (dlg.opened)
                dlg.info = settings.dataInfo();
        }
    }

    // ------------------------------------------------------------ small parts
    component Btn: Rectangle {
        id: b
        property string label: ""
        property bool primary: false
        property bool toneDanger: false
        property bool small: false
        signal clicked()
        implicitWidth: bLabel.implicitWidth + (b.small ? 20 : 30)
        implicitHeight: theme.textSize + (b.small ? 14 : 22)
        radius: Math.min(4, theme.radius)
        color: b.primary ? (bMouse.containsMouse ? theme.colors.accentHover : theme.colors.accent)
             : (bMouse.containsMouse ? (b.toneDanger ? theme.colors.dangerSoft : theme.colors.cardHover)
                                     : theme.colors.chip)
        border.width: 1
        border.color: b.primary ? theme.colors.accent
                    : (b.toneDanger ? theme.colors.danger : theme.colors.border)
        opacity: b.enabled ? 1 : 0.45
        Text {
            id: bLabel
            anchors.centerIn: parent
            text: b.label
            color: b.primary ? theme.colors.accentText : (b.toneDanger ? theme.colors.danger : theme.colors.fg)
            font.pixelSize: b.small ? theme.textSize - 1 : theme.textSize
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

    component Chip: Rectangle {
        id: c
        property string label: ""
        property bool selected: false
        signal clicked()
        implicitWidth: cLabel.implicitWidth + 22
        implicitHeight: theme.textSize + 16
        radius: Math.min(4, theme.radius)
        color: c.selected ? theme.colors.accent
             : (cMouse.containsMouse ? theme.colors.cardHover : theme.colors.chip)
        border.width: 1
        border.color: c.selected ? theme.colors.accent : theme.colors.border
        Text {
            id: cLabel
            anchors.centerIn: parent
            text: c.label
            color: c.selected ? theme.colors.accentText : theme.colors.fg
            font.pixelSize: theme.textSize
            font.bold: c.selected
        }
        MouseArea {
            id: cMouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: c.clicked()
        }
    }

    component Toggle: Rectangle {
        id: t
        property bool checked: false
        signal toggled()
        implicitWidth: 40
        implicitHeight: 22
        radius: height / 2
        color: t.checked ? theme.colors.accent : theme.colors.chip
        border.width: 1
        border.color: t.checked ? theme.colors.accent : theme.colors.border
        Rectangle {
            width: 16
            height: 16
            radius: 8
            y: (t.height - height) / 2
            x: t.checked ? t.width - width - 3 : 3
            color: t.checked ? theme.colors.accentText : theme.colors.fgMuted
            Behavior on x { NumberAnimation { duration: 90 } }
        }
        MouseArea {
            id: tMouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: t.toggled()
        }
    }

    component Field: Rectangle {
        id: f
        property alias text: ti.text
        property string placeholder: ""
        signal edited(string text)
        implicitHeight: theme.textSize + 20
        radius: Math.min(4, theme.radius)
        color: theme.colors.bg
        border.width: 1
        border.color: ti.activeFocus ? theme.colors.accent : theme.colors.border
        TextInput {
            id: ti
            anchors.fill: parent
            anchors.leftMargin: 10
            anchors.rightMargin: 10
            verticalAlignment: TextInput.AlignVCenter
            color: theme.colors.fg
            selectionColor: theme.colors.accent
            selectedTextColor: theme.colors.accentText
            font.pixelSize: theme.textSize
            clip: true
            selectByMouse: true
            onTextEdited: f.edited(text)
        }
        Text {
            anchors.left: parent.left
            anchors.leftMargin: 10
            anchors.right: parent.right
            anchors.rightMargin: 10
            anchors.verticalCenter: parent.verticalCenter
            visible: ti.text.length === 0
            text: f.placeholder
            color: theme.colors.fgDim
            font.pixelSize: theme.textSize
            elide: Text.ElideRight
        }
    }

    component Hint: Text {
        color: theme.colors.fgMuted
        font.pixelSize: Math.max(9, theme.textSize - 1)
        wrapMode: Text.WordWrap
    }

    // A titled card that lays out its children in a column.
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
                    text: qsTr("Settings")
                    color: theme.colors.fg
                    font.pixelSize: theme.textSize + 6
                    font.bold: true
                }
                Item { Layout.fillWidth: true }
                Rectangle {
                    width: 30
                    height: 30
                    radius: Math.min(4, theme.radius)
                    color: settingsCloseMouse.containsMouse ? theme.colors.cardHover : "transparent"
                    Text {
                        anchors.centerIn: parent
                        text: "✕"
                        color: settingsCloseMouse.containsMouse ? theme.colors.fg : theme.colors.fgMuted
                        font.pixelSize: theme.textSize + 1
                    }
                    MouseArea {
                        id: settingsCloseMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: dlg.close()
                    }
                }
            }

            // scrollable body
            Flickable {
                id: flick
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.topMargin: 14
                contentWidth: width
                contentHeight: content.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: SlimScrollBar { }

                ColumnLayout {
                    id: content
                    width: flick.width - 10
                    spacing: 12

                    // ---- Registry --------------------------------------------
                    Section {
                        title: qsTr("Registry")
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Field {
                                id: registryField
                                Layout.fillWidth: true
                                placeholder: qsTr("https://plugins.omarchy.org (auto)")
                                text: settings.registryBase
                                onEdited: function(t) { settings.registryBase = t }
                            }
                            Btn {
                                label: qsTr("Auto")
                                enabled: settings.registryBase.length > 0
                                onClicked: {
                                    settings.registryBase = "";
                                    registryField.text = "";
                                }
                            }
                        }
                        Hint {
                            Layout.fillWidth: true
                            text: qsTr("Effective URL: %1").arg(dlg.info.registryBaseEffective || "—")
                                  + "\n" + (settings.registryBase.length === 0
                                            ? qsTr("Automatic: probes plugins.omarchy.org, then falls back to plugins-2.omarchy.org. Leave empty for auto.")
                                            : qsTr("A custom http(s) URL replaces the automatic probe."))
                        }
                    }

                    // ---- Appearance ------------------------------------------
                    Section {
                        title: qsTr("Appearance")
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Text {
                                text: qsTr("Theme")
                                color: theme.colors.fg
                                font.pixelSize: theme.textSize
                            }
                            Item { Layout.fillWidth: true }
                            Chip {
                                label: qsTr("Auto")
                                selected: settings.themeMode === "auto"
                                onClicked: settings.themeMode = "auto"
                            }
                            Chip {
                                label: qsTr("Dark")
                                selected: settings.themeMode === "dark"
                                onClicked: settings.themeMode = "dark"
                            }
                            Chip {
                                label: qsTr("Light")
                                selected: settings.themeMode === "light"
                                onClicked: settings.themeMode = "light"
                            }
                        }
                        Hint {
                            Layout.fillWidth: true
                            text: qsTr("Auto follows the Omarchy theme. Dark / Light force the built-in palette. Currently: %1.")
                                  .arg(theme.effectiveMode)
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            Layout.topMargin: 4
                            spacing: 8
                            Text {
                                text: qsTr("Corner radius")
                                color: theme.colors.fg
                                font.pixelSize: theme.textSize
                            }
                            Item { Layout.fillWidth: true }
                            Chip {
                                label: qsTr("Follow Hyprland")
                                selected: settings.radiusOverride < 0
                                onClicked: settings.radiusOverride = settings.radiusOverride < 0 ? Math.max(0, theme.radius) : -1
                            }
                            Text {
                                Layout.preferredWidth: 34
                                horizontalAlignment: Text.AlignRight
                                text: (settings.radiusOverride < 0 ? theme.radius : settings.radiusOverride) + " px"
                                color: theme.colors.fg
                                font.pixelSize: theme.textSize
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            visible: settings.radiusOverride >= 0
                            Slider {
                                id: radiusSlider
                                Layout.fillWidth: true
                                from: 0
                                to: 24
                                stepSize: 1
                                value: Math.max(0, settings.radiusOverride)
                                onMoved: settings.radiusOverride = Math.round(value)
                                background: Rectangle {
                                    x: radiusSlider.leftPadding
                                    y: radiusSlider.topPadding + radiusSlider.availableHeight / 2 - height / 2
                                    implicitWidth: 180
                                    implicitHeight: 4
                                    width: radiusSlider.availableWidth
                                    height: 4
                                    radius: 2
                                    color: theme.colors.chip
                                    Rectangle {
                                        width: radiusSlider.visualPosition * parent.width
                                        height: parent.height
                                        radius: 2
                                        color: theme.colors.accent
                                    }
                                }
                                handle: Rectangle {
                                    x: radiusSlider.leftPadding + radiusSlider.visualPosition * (radiusSlider.availableWidth - width)
                                    y: radiusSlider.topPadding + radiusSlider.availableHeight / 2 - height / 2
                                    width: 16
                                    height: 16
                                    radius: 8
                                    color: radiusSlider.pressed ? theme.colors.accentHover : theme.colors.accent
                                }
                            }
                        }
                        Hint {
                            Layout.fillWidth: true
                            text: settings.radiusOverride < 0
                                  ? qsTr("Following Hyprland (decoration:rounding = %1).").arg(theme.radius)
                                  : qsTr("Fixed corner radius; Hyprland is ignored.")
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            Layout.topMargin: 4
                            spacing: 8
                            Text {
                                text: qsTr("Text size")
                                color: theme.colors.fg
                                font.pixelSize: theme.textSize
                            }
                            Item { Layout.fillWidth: true }
                            Chip {
                                label: qsTr("Follow shell.toml")
                                selected: settings.textSizeOverride < 0
                                onClicked: settings.textSizeOverride = settings.textSizeOverride < 0 ? theme.textSize : -1
                            }
                            Text {
                                Layout.preferredWidth: 40
                                horizontalAlignment: Text.AlignRight
                                text: (settings.textSizeOverride < 0 ? theme.textSize : settings.textSizeOverride) + " px"
                                color: theme.colors.fg
                                font.pixelSize: theme.textSize
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            visible: settings.textSizeOverride >= 0
                            Slider {
                                id: textSizeSlider
                                Layout.fillWidth: true
                                from: 9
                                to: 32
                                stepSize: 1
                                value: Math.max(9, settings.textSizeOverride)
                                onMoved: settings.textSizeOverride = Math.round(value)
                                background: Rectangle {
                                    x: textSizeSlider.leftPadding
                                    y: textSizeSlider.topPadding + textSizeSlider.availableHeight / 2 - height / 2
                                    implicitWidth: 180
                                    implicitHeight: 4
                                    width: textSizeSlider.availableWidth
                                    height: 4
                                    radius: 2
                                    color: theme.colors.chip
                                    Rectangle {
                                        width: textSizeSlider.visualPosition * parent.width
                                        height: parent.height
                                        radius: 2
                                        color: theme.colors.accent
                                    }
                                }
                                handle: Rectangle {
                                    x: textSizeSlider.leftPadding + textSizeSlider.visualPosition * (textSizeSlider.availableWidth - width)
                                    y: textSizeSlider.topPadding + textSizeSlider.availableHeight / 2 - height / 2
                                    width: 16
                                    height: 16
                                    radius: 8
                                    color: textSizeSlider.pressed ? theme.colors.accentHover : theme.colors.accent
                                }
                            }
                        }
                        Hint {
                            Layout.fillWidth: true
                            text: settings.textSizeOverride < 0
                                  ? qsTr("Following ~/.config/omarchy/shell.toml ([font] base-size = %1).").arg(theme.textSize)
                                  : qsTr("Fixed text size; shell.toml is ignored.")
                        }
                    }

                    // ---- Updates ---------------------------------------------
                    Section {
                        title: qsTr("Updates")
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Text {
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                text: qsTr("Check for updates shortly after startup")
                                color: theme.colors.fg
                                font.pixelSize: theme.textSize
                            }
                            Toggle {
                                checked: settings.autoCheckUpdates
                                onToggled: settings.autoCheckUpdates = !settings.autoCheckUpdates
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Layout.topMargin: 4
                            spacing: 8
                            Field {
                                id: feedField
                                Layout.fillWidth: true
                                placeholder: settings.appUpdateFeedDefault
                                text: settings.appUpdateFeed
                                onEdited: function(t) { settings.appUpdateFeed = t }
                            }
                            Btn {
                                label: qsTr("Default")
                                enabled: settings.appUpdateFeed !== settings.appUpdateFeedDefault
                                onClicked: {
                                    settings.appUpdateFeed = settings.appUpdateFeedDefault;
                                    feedField.text = settings.appUpdateFeed;
                                }
                            }
                        }
                        Hint {
                            Layout.fillWidth: true
                            text: qsTr("App update manifest: a static wmlUpdate manifest.json (checked, downloaded and verified by wml-update). Leave empty to skip the app update check.")
                        }
                    }

                    // ---- Data ------------------------------------------------
                    Section {
                        title: qsTr("Data")
                        Repeater {
                            model: [
                                [qsTr("Plugins in catalog index"), String(dlg.info.catalogCount || 0)],
                                [qsTr("Index built"), dlg.info.catalogBuiltAtText || "—"],
                                [qsTr("Index ETag"), dlg.info.catalogEtag || "—"],
                                [qsTr("Index database size"), dlg.formatBytes(dlg.info.catalogDbSize)],
                                [qsTr("HTTP cache size"), dlg.formatBytes(dlg.info.httpCacheBytes)]
                            ]
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 10
                                Text {
                                    Layout.preferredWidth: 180
                                    text: modelData[0]
                                    color: theme.colors.fgMuted
                                    font.pixelSize: Math.max(9, theme.textSize - 1)
                                }
                                Text {
                                    Layout.fillWidth: true
                                    text: modelData[1]
                                    color: theme.colors.fg
                                    font.pixelSize: Math.max(9, theme.textSize - 1)
                                    elide: Text.ElideMiddle
                                }
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Layout.topMargin: 4
                            spacing: 8
                            Btn {
                                small: true
                                label: qsTr("Clear HTTP cache")
                                onClicked: settings.clearHttpCache()
                            }
                            Btn {
                                small: true
                                label: qsTr("Reset catalog index")
                                onClicked: settings.resetCatalogIndex()
                            }
                            Btn {
                                small: true
                                toneDanger: true
                                label: qsTr("Reset pinned keys")
                                onClicked: settings.resetPinnedKeys()
                            }
                            Item { Layout.fillWidth: true }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Btn {
                                small: true
                                label: qsTr("Open config folder")
                                onClicked: settings.openConfigFolder()
                            }
                            Btn {
                                small: true
                                label: qsTr("Open cache folder")
                                onClicked: settings.openCacheFolder()
                            }
                            Item { Layout.fillWidth: true }
                        }
                        Hint {
                            Layout.fillWidth: true
                            text: qsTr("Resetting the catalog index deletes the SQLite file and downloads catalog.json again. Resetting pinned keys removes the TOFU registry signing keys; the next registry install trusts the current key again.")
                        }
                    }

                    // ---- About -----------------------------------------------
                    Section {
                        title: qsTr("About")
                        Repeater {
                            model: [
                                [qsTr("App version"), dlg.info.appVersion || "—"],
                                [qsTr("Registry (effective)"), dlg.info.registryBaseEffective || "—"],
                                [qsTr("Config file"), dlg.info.configPath || "—"],
                                [qsTr("State dir"), dlg.info.stateDir || "—"],
                                [qsTr("Cache dir"), dlg.info.cacheDir || "—"],
                                [qsTr("Catalog helper"), dlg.info.helperPath || "—"]
                            ]
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 10
                                Text {
                                    Layout.preferredWidth: 180
                                    text: modelData[0]
                                    color: theme.colors.fgMuted
                                    font.pixelSize: Math.max(9, theme.textSize - 1)
                                }
                                Text {
                                    Layout.fillWidth: true
                                    text: modelData[1]
                                    color: theme.colors.fg
                                    font.pixelSize: Math.max(9, theme.textSize - 1)
                                    elide: Text.ElideMiddle
                                }
                            }
                        }
                        Text {
                            Layout.fillWidth: true
                            Layout.topMargin: 4
                            text: qsTr("Pinned registry signing keys (TOFU)")
                            color: theme.colors.fgMuted
                            font.pixelSize: Math.max(9, theme.textSize - 1)
                        }
                        Repeater {
                            model: dlg.info.pinnedKeys || []
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 10
                                Text {
                                    Layout.preferredWidth: 180
                                    text: modelData.host
                                    color: theme.colors.fgMuted
                                    font.pixelSize: Math.max(9, theme.textSize - 1)
                                    elide: Text.ElideRight
                                }
                                Text {
                                    Layout.fillWidth: true
                                    text: modelData.fingerprint || "—"
                                    color: theme.colors.accent
                                    font.pixelSize: Math.max(9, theme.textSize - 1)
                                    elide: Text.ElideRight
                                }
                            }
                        }
                        Text {
                            Layout.fillWidth: true
                            visible: (dlg.info.pinnedKeys || []).length === 0
                            text: qsTr("No signing keys pinned yet.")
                            color: theme.colors.fgDim
                            font.pixelSize: Math.max(9, theme.textSize - 1)
                        }
                    }
                }
            }

            // footer
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 14
                spacing: 10
                Btn {
                    small: true
                    toneDanger: true
                    label: qsTr("Reset to defaults")
                    onClicked: settings.resetToDefaults()
                }
                Item { Layout.fillWidth: true }
                Btn {
                    primary: true
                    label: qsTr("Done")
                    onClicked: dlg.close()
                }
            }
        }
    }
}
