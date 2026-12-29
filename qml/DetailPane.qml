import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window

// Content of the floating detail card: everything known about the selected
// plugin, plus the actions. The card around it (scrim, centring, open/close
// animation, responsive size) lives in Main.qml; this item fills that card and
// scrolls its content when it overflows.
//
// The card can take the keyboard itself: Space closes it, Enter runs the main action
// (install), Esc closes the card, and Tab moves between the card and the
// preview image (which has its own zoom keys).
Item {
    id: pane

    focus: true
    activeFocusOnTab: false

    property var detail: ({})
    property string logText: ""
    property bool busy: false
    property string busyKind: ""
    property string busyId: ""
    property bool omarchyAvailable: true
    property string baseUrl: ""

    signal installRequested()
    signal removeRequested()
    signal updateRequested()
    signal closeRequested()

    readonly property bool isRegistry: detail.source === "registry"
    readonly property bool builtin: detail.builtin === true
    readonly property bool installed: detail.installed === true
    readonly property bool installable: detail.installable === true
    // The installer is currently working on the plugin shown here.
    readonly property bool busyHere: busy && busyId === (detail.id || "")
    readonly property string monoFamily: Qt.platform.os === "osx" ? "Menlo" : "monospace"
    readonly property string detailKey: (detail.id || "") + "|" + (detail.source || "")

    // Natural height of the whole content column; the card sizes itself to
    // this (capped to the window) and scrolls once it does not fit.
    readonly property real contentHeight: scroll.contentHeight

    // Two-step removal: first click arms the button, second click removes.
    property bool removeArmed: false
    property bool copied: false

    // Action button labels; while this plugin is the busy one they switch to
    // the progressive form and the buttons are disabled.
    readonly property string installLabel: (busyHere && busyKind === "install") ? qsTr("Installing…") : qsTr("Install")
    readonly property string removeLabel: (busyHere && busyKind === "remove") ? qsTr("Removing…")
                                         : (removeArmed ? qsTr("Confirm remove") : qsTr("Remove"))
    readonly property string updateLabel: (busyHere && busyKind === "update") ? qsTr("Updating…") : qsTr("Update")

    // Type scale follows `omarchy display text size`.
    readonly property int fsSmall: theme.textSize - 1
    readonly property int fsMeta: theme.textSize
    readonly property int fsBody: theme.textSize + 1
    readonly property int fsAction: theme.textSize + 2
    readonly property int fsTitle: theme.textSize + 10
    readonly property int rSmall: Math.min(4, theme.radius)

    // A fill colour for the confirm-removal button: dark ink on a bright danger
    // colour, white on a dark one, so the label reads on light and dark themes.
    readonly property color dangerFill: theme.colors.danger
    readonly property color dangerInk: (0.2126 * dangerFill.r + 0.7152 * dangerFill.g + 0.0722 * dangerFill.b) > 0.55
                                       ? "#0b0c10" : "#ffffff"
    // Hovering a danger fill brightens it on a dark theme, but on a light theme
    // the ink is white, so darken instead to keep the label readable.
    readonly property color dangerFillHover: theme.light ? Qt.darker(dangerFill, 1.12) : Qt.lighter(dangerFill, 1.15)
    // Warning / danger text on their tinted boxes: on a light theme the raw hue
    // is too pale against a pale tint, so darken it until it reads.
    readonly property color warnText: theme.light ? Qt.darker(theme.colors.warn, 1.8) : theme.colors.warn
    readonly property color dangerText: theme.light ? Qt.darker(theme.colors.danger, 1.4) : theme.colors.danger

    // The keyboard belongs to the card itself (or to the preview image, whose
    // zoom keys live there), not to one of its text fields. (`activeFocus` on
    // the card is not set when a descendant holds it, so compare with the
    // window's active item directly.)
    readonly property bool keyboardFocused: Window.activeFocusItem === pane || Window.activeFocusItem === viewer
    // The main action (Enter with the card focused): install when it can.
    readonly property bool canInstall: !installed && installable && omarchyAvailable && !busy

    function primaryAction() {
        if (canInstall)
            installRequested();
    }

    // Space toggles the card like the ? sheet: grid Space opens it, card Space closes it.
    Keys.onSpacePressed: function(event) {
        if (pane.keyboardFocused) {
            pane.closeRequested();
            event.accepted = true;
        } else {
            event.accepted = false;
        }
    }
    Keys.onReturnPressed: function(event) {
        if (pane.keyboardFocused) {
            pane.primaryAction();
            event.accepted = true;
        } else {
            event.accepted = false;
        }
    }
    Keys.onEnterPressed: function(event) {
        if (pane.keyboardFocused) {
            pane.primaryAction();
            event.accepted = true;
        } else {
            event.accepted = false;
        }
    }
    Keys.onEscapePressed: function(event) {
        if (pane.keyboardFocused) {
            pane.closeRequested();
            event.accepted = true;
        } else {
            event.accepted = false;
        }
    }
    // Tab inside the card goes to the preview image (when there is one); the
    // grid behind the scrim never gets the keyboard back by tabbing.
    Keys.onTabPressed: function(event) {
        if (viewer.visible)
            viewer.forceActiveFocus();
        event.accepted = true;
    }
    Keys.onBacktabPressed: function(event) {
        event.accepted = true;
    }

    readonly property string image: (detail.detailImage && detail.detailImage.length) ? detail.detailImage
                                 : ((detail.thumbnail && detail.thumbnail.length) ? detail.thumbnail : "")

    readonly property var badges: {
        var b = [];
        if (detail.builtin === true) b.push(qsTr("Built-in"));
        if (detail.builtin === true && detail.installed === true) b.push(qsTr("Installed"));
        if (detail.version) b.push("v" + detail.version);
        if (detail.kind) b.push(detail.kind);
        if (detail.categoryLabel || detail.category) b.push(detail.categoryLabel || detail.category);
        if (detail.license) b.push(detail.license);
        if (detail.rating > 0) b.push("★ " + Number(detail.rating).toFixed(1));
        if (detail.stars > 0) b.push("★ " + detail.stars);
        if (detail.downloads > 0) b.push("↓ " + detail.downloads);
        if (detail.verification === "verified") b.push(qsTr("Verified"));
        else if (detail.verification === "unverified") b.push(qsTr("Unverified"));
        else if (detail.verification === "registry") b.push(qsTr("Registry"));
        return b;
    }

    function disarm() {
        removeArmed = false;
        armTimer.stop();
    }

    // A different plugin came up (or the same one after a stale state): reset
    // the confirm/copied affordances, the preview zoom and the scroll position.
    onDetailKeyChanged: {
        disarm();
        copied = false;
        copyTimer.stop();
        viewer.reset();
        scroll.contentY = 0;
    }
    onBusyChanged: {
        if (busy)
            disarm();
    }

    Timer {
        id: armTimer
        interval: 3000
        onTriggered: pane.removeArmed = false
    }

    Timer {
        id: copyTimer
        interval: 1600
        onTriggered: pane.copied = false
    }

    // Flickable rather than ScrollView: the attached ScrollBar gets sized and
    // positioned by the Flickable itself, which keeps the slim scrollbar working.
    Flickable {
        id: scroll
        anchors.fill: parent
        clip: true
        contentWidth: width
        contentHeight: contentColumn.implicitHeight
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: SlimScrollBar { }

        ColumnLayout {
            id: contentColumn
            x: 18
            y: 0
            width: scroll.width - 36
            spacing: 12

            // ---- header -------------------------------------------------
            ColumnLayout {
                Layout.fillWidth: true
                Layout.topMargin: 18
                spacing: 6

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12

                    Text {
                        Layout.fillWidth: true
                        text: detail.name || ""
                        color: theme.colors.fg
                        font.pixelSize: pane.fsTitle
                        font.bold: true
                        wrapMode: Text.Wrap
                    }
                    Rectangle {
                        objectName: "detailCloseButton"
                        Layout.alignment: Qt.AlignTop
                        Layout.preferredWidth: 28
                        Layout.preferredHeight: 28
                        radius: width / 2
                        color: closeMouse.containsMouse ? theme.colors.chip : "transparent"
                        Text {
                            anchors.centerIn: parent
                            text: "✕"
                            color: closeMouse.containsMouse ? theme.colors.fg : theme.colors.fgMuted
                            font.pixelSize: pane.fsBody
                        }
                        MouseArea {
                            id: closeMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: pane.closeRequested()
                        }
                    }
                }
                Text {
                    Layout.fillWidth: true
                    visible: (detail.author || "").length > 0
                    text: detail.author || ""
                    color: theme.colors.fgMuted
                    font.pixelSize: pane.fsBody
                    elide: Text.ElideRight
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: theme.colors.border
            }

            // ---- preview image (zoomable) --------------------------------
            ImageViewer {
                id: viewer
                objectName: "imageViewer"
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(400, Math.round(width * 0.56))
                visible: pane.image.length > 0
                source: pane.image
                onFocusReturnRequested: pane.forceActiveFocus()
            }

            // ---- badges ---------------------------------------------------
            Flow {
                Layout.fillWidth: true
                spacing: 6
                Repeater {
                    model: pane.badges
                    Rectangle {
                        radius: pane.rSmall
                        color: theme.colors.chip
                        width: badgeLabel.implicitWidth + 16
                        height: 24
                        Text {
                            id: badgeLabel
                            anchors.centerIn: parent
                            text: modelData
                            color: theme.colors.fgMuted
                            font.pixelSize: pane.fsSmall
                        }
                    }
                }
            }

            // ---- actions ----------------------------------------------------
            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                // Install
                Rectangle {
                    id: installBtn
                    objectName: "installBtn"
                    visible: !pane.installed && pane.installable
                    Layout.preferredWidth: 112
                    Layout.preferredHeight: 38
                    radius: theme.radius
                    color: pane.omarchyAvailable && !pane.busy
                           ? (installMouse.containsMouse ? theme.colors.accentHover : theme.colors.accent)
                           : (pane.busyHere ? theme.colors.accentSoft : theme.colors.chip)
                    opacity: pane.busyHere || (pane.omarchyAvailable && !pane.busy) ? 1 : 0.62
                    Behavior on color { ColorAnimation { duration: 90 } }
                    Text {
                        anchors.centerIn: parent
                        text: pane.installLabel
                        color: pane.omarchyAvailable && !pane.busy ? theme.colors.accentText
                             : (pane.busyHere ? theme.colors.fg : theme.colors.fgMuted)
                        font.pixelSize: pane.fsAction
                        font.bold: true
                    }
                    MouseArea {
                        id: installMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        enabled: pane.omarchyAvailable && !pane.busy
                        cursorShape: Qt.PointingHandCursor
                        onClicked: pane.installRequested()
                    }
                }

                // Installed state: remove + update (builtin plugins cannot be removed or updated)
                Rectangle {
                    id: removeBtn
                    objectName: "removeBtn"
                    visible: pane.installed && !pane.builtin
                    Layout.preferredWidth: 112
                    Layout.preferredHeight: 38
                    radius: theme.radius
                    color: pane.removeArmed
                           ? (removeMouse.containsMouse ? pane.dangerFillHover : pane.dangerFill)
                           : (removeMouse.containsMouse ? theme.colors.dangerSoft : theme.colors.chip)
                    border.width: 1
                    border.color: pane.removeArmed ? theme.colors.danger : theme.colors.border
                    opacity: pane.busy || !pane.omarchyAvailable ? 0.58 : 1
                    Behavior on color { ColorAnimation { duration: 90 } }
                    Text {
                        anchors.centerIn: parent
                        text: pane.removeLabel
                        color: pane.removeArmed ? pane.dangerInk : pane.dangerText
                        font.pixelSize: pane.fsAction
                        font.bold: true
                    }
                    MouseArea {
                        id: removeMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        enabled: !pane.busy && pane.omarchyAvailable
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            if (pane.removeArmed) {
                                pane.disarm();
                                pane.removeRequested();
                            } else {
                                pane.removeArmed = true;
                                armTimer.restart();
                            }
                        }
                    }
                }

                Rectangle {
                    id: updateBtn
                    objectName: "updateBtn"
                    visible: pane.installed && !pane.isRegistry && !pane.builtin
                    Layout.preferredWidth: 84
                    Layout.preferredHeight: 38
                    radius: theme.radius
                    color: updateMouse.containsMouse ? theme.colors.cardHover : theme.colors.card
                    border.width: 1
                    border.color: updateMouse.containsMouse ? theme.colors.borderStrong : theme.colors.border
                    opacity: pane.busy || !pane.omarchyAvailable ? 0.58 : 1
                    Text {
                        anchors.centerIn: parent
                        text: pane.updateLabel
                        color: theme.colors.fg
                        font.pixelSize: pane.fsBody
                    }
                    MouseArea {
                        id: updateMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        enabled: !pane.busy && pane.omarchyAvailable
                        cursorShape: Qt.PointingHandCursor
                        onClicked: pane.updateRequested()
                    }
                }

                Item { Layout.fillWidth: true }

                // Links
                Rectangle {
                    visible: (detail.pageUrl || "").length > 0
                    Layout.preferredWidth: 80
                    Layout.preferredHeight: 38
                    radius: theme.radius
                    color: pageMouse.containsMouse ? theme.colors.cardHover : theme.colors.card
                    border.width: 1
                    border.color: pageMouse.containsMouse ? theme.colors.borderStrong : theme.colors.border
                    Text {
                        anchors.centerIn: parent
                        text: qsTr("Page")
                        color: theme.colors.fg
                        font.pixelSize: pane.fsBody
                    }
                    MouseArea {
                        id: pageMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: Qt.openUrlExternally(detail.pageUrl)
                    }
                }
                Rectangle {
                    visible: (detail.repo || "").length > 0
                    Layout.preferredWidth: 80
                    Layout.preferredHeight: 38
                    radius: theme.radius
                    color: repoMouse.containsMouse ? theme.colors.cardHover : theme.colors.card
                    border.width: 1
                    border.color: repoMouse.containsMouse ? theme.colors.borderStrong : theme.colors.border
                    Text {
                        anchors.centerIn: parent
                        text: qsTr("Repo")
                        color: theme.colors.fg
                        font.pixelSize: pane.fsBody
                    }
                    MouseArea {
                        id: repoMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: Qt.openUrlExternally(detail.repo)
                    }
                }
            }

            // ---- builtin note ------------------------------------------------
            Rectangle {
                visible: pane.builtin
                Layout.fillWidth: true
                radius: theme.radius
                color: theme.colors.chip
                implicitHeight: builtinNote.implicitHeight + 20
                Text {
                    id: builtinNote
                    anchors.fill: parent
                    anchors.margins: 10
                    text: qsTr("Built-in plugin: ships with Omarchy and cannot be removed or updated.")
                    color: theme.colors.fgMuted
                    font.pixelSize: pane.fsMeta
                    wrapMode: Text.Wrap
                }
            }

            Text {
                Layout.fillWidth: true
                visible: !pane.omarchyAvailable
                text: qsTr("The omarchy command was not found: this is a browse-only preview. Install and remove on Omarchy (Arch Linux).")
                color: theme.colors.fgDim
                font.pixelSize: pane.fsSmall
                wrapMode: Text.Wrap
            }

            // ---- not installable hint ----------------------------------------
            Rectangle {
                visible: !pane.installable && !pane.installed
                Layout.fillWidth: true
                radius: theme.radius
                color: theme.colors.warnSoft
                implicitHeight: notInstallable.implicitHeight + 20
                Text {
                    id: notInstallable
                    anchors.fill: parent
                    anchors.margins: 10
                    text: (detail.installNote ? detail.installNote + "\n" : "") + qsTr("This entry cannot be installed in one step; follow the repository instructions to set it up.")
                    color: pane.warnText
                    font.pixelSize: pane.fsMeta
                    wrapMode: Text.Wrap
                }
            }

            // ---- notices (registry) -------------------------------------------
            Repeater {
                model: (detail.source === "registry" && detail.notices) ? detail.notices : []
                Rectangle {
                    Layout.fillWidth: true
                    radius: theme.radius
                    color: modelData.tone === "danger" || modelData.tone === "error" ? theme.colors.dangerSoft : theme.colors.warnSoft
                    implicitHeight: noticeCol.implicitHeight + 20
                    ColumnLayout {
                        id: noticeCol
                        anchors.fill: parent
                        anchors.margins: 10
                        spacing: 3
                        Text {
                            text: modelData.title || modelData.kind || qsTr("Notice")
                            color: modelData.tone === "danger" ? pane.dangerText : pane.warnText
                            font.pixelSize: pane.fsBody
                            font.bold: true
                        }
                        Text {
                            Layout.fillWidth: true
                            text: modelData.body || ""
                            color: theme.colors.fg
                            font.pixelSize: pane.fsMeta
                            wrapMode: Text.Wrap
                        }
                    }
                }
            }

            // ---- description ------------------------------------------------------
            Text {
                Layout.fillWidth: true
                visible: (detail.summary || "").length > 0
                text: detail.summary || ""
                color: theme.colors.fg
                font.pixelSize: pane.fsBody
                wrapMode: Text.Wrap
                lineHeight: 1.25
            }

            // ---- tags ---------------------------------------------------------
            Flow {
                Layout.fillWidth: true
                spacing: 6
                visible: (detail.tags || []).length > 0
                Repeater {
                    model: detail.tags || []
                    Rectangle {
                        radius: pane.rSmall
                        color: "transparent"
                        border.width: 1
                        border.color: theme.colors.border
                        width: tagText.implicitWidth + 16
                        height: 22
                        Text {
                            id: tagText
                            anchors.centerIn: parent
                            text: "#" + modelData
                            color: theme.colors.fgDim
                            font.pixelSize: pane.fsSmall
                        }
                    }
                }
            }

            // ---- install command --------------------------------------------------
            Rectangle {
                visible: (detail.installCommand || "").length > 0
                Layout.fillWidth: true
                radius: theme.radius
                color: theme.colors.card
                border.width: 1
                border.color: theme.colors.border
                implicitHeight: cmdText.implicitHeight + 20

                Text {
                    id: cmdPrompt
                    anchors.left: parent.left
                    anchors.leftMargin: 10
                    anchors.top: parent.top
                    anchors.topMargin: 10
                    text: "$"
                    color: theme.colors.accent
                    font.family: pane.monoFamily
                    font.pixelSize: pane.fsMeta
                }
                TextEdit {
                    id: cmdText
                    anchors.left: cmdPrompt.right
                    anchors.leftMargin: 6
                    anchors.top: parent.top
                    anchors.topMargin: 10
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 10
                    anchors.right: copyBtn.left
                    anchors.rightMargin: 8
                    readOnly: true
                    selectByMouse: true
                    text: detail.installCommand || ""
                    color: theme.colors.fgMuted
                    font.family: pane.monoFamily
                    font.pixelSize: pane.fsMeta
                    wrapMode: Text.WrapAnywhere
                    selectionColor: theme.colors.accent
                    selectedTextColor: theme.colors.accentText
                }
                Rectangle {
                    id: copyBtn
                    objectName: "copyBtn"
                    anchors.right: parent.right
                    anchors.rightMargin: 8
                    anchors.top: parent.top
                    anchors.topMargin: 8
                    width: 56
                    height: 24
                    radius: pane.rSmall
                    color: pane.copied ? theme.colors.ok
                         : (copyMouse.containsMouse ? theme.colors.cardHover : theme.colors.bgAlt)
                    border.width: 1
                    border.color: pane.copied ? theme.colors.ok
                                 : (copyMouse.containsMouse ? theme.colors.borderStrong : theme.colors.border)
                    Behavior on color { ColorAnimation { duration: 100 } }
                    Text {
                        anchors.centerIn: parent
                        text: pane.copied ? qsTr("Copied") : qsTr("Copy")
                        color: pane.copied ? "#0b0c10"
                             : (copyMouse.containsMouse ? theme.colors.fg : theme.colors.fgMuted)
                        font.pixelSize: pane.fsSmall
                        font.bold: pane.copied
                    }
                    MouseArea {
                        id: copyMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            cmdText.selectAll();
                            cmdText.copy();
                            pane.copied = true;
                            copyTimer.restart();
                        }
                    }
                }
            }

            // ---- capabilities (registry) -------------------------------------------
            ColumnLayout {
                visible: detail.source === "registry" && !!detail.capabilities && !!detail.capabilities.rows
                         && detail.capabilities.rows.length > 0
                Layout.fillWidth: true
                spacing: 4
                Text {
                    text: qsTr("Capabilities and access")
                    color: theme.colors.fg
                    font.pixelSize: pane.fsBody
                    font.bold: true
                }
                Repeater {
                    model: (detail.capabilities && detail.capabilities.rows) ? detail.capabilities.rows : []
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Text {
                            text: modelData.label || ""
                            color: theme.colors.fgMuted
                            font.pixelSize: pane.fsMeta
                            Layout.preferredWidth: 110
                        }
                        Text {
                            Layout.fillWidth: true
                            text: (modelData.items || []).join(", ")
                            color: modelData.code ? theme.colors.fg : theme.colors.fgMuted
                            font.family: modelData.code ? pane.monoFamily : Qt.application.font.family
                            font.pixelSize: pane.fsMeta
                            wrapMode: Text.Wrap
                        }
                    }
                }
            }

            // ---- versions (registry) -----------------------------------------------
            ColumnLayout {
                visible: detail.source === "registry" && (detail.versions || []).length > 0
                Layout.fillWidth: true
                spacing: 4
                Text {
                    text: qsTr("Versions")
                    color: theme.colors.fg
                    font.pixelSize: pane.fsBody
                    font.bold: true
                }
                Repeater {
                    model: (detail.versions || []).slice(0, 8)
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        Text {
                            text: modelData.version || ""
                            color: theme.colors.fg
                            font.pixelSize: pane.fsMeta
                        }
                        Text {
                            visible: !!modelData.yanked
                            text: qsTr("Yanked")
                            color: pane.dangerText
                            font.pixelSize: pane.fsSmall
                        }
                        Item { Layout.fillWidth: true }
                        Text {
                            text: modelData.published_at ? String(modelData.published_at).slice(0, 10) : ""
                            color: theme.colors.fgDim
                            font.pixelSize: pane.fsSmall
                        }
                    }
                }
            }

            // ---- readme (registry) -------------------------------------------------
            Text {
                Layout.fillWidth: true
                visible: detail.source === "registry" && (detail.readme || "").length > 0
                textFormat: Text.MarkdownText
                text: detail.readme || ""
                color: theme.colors.fgMuted
                font.pixelSize: pane.fsBody
                wrapMode: Text.Wrap
                lineHeight: 1.3
            }

            // ---- install log ----------------------------------------------------------
            ColumnLayout {
                visible: pane.logText.length > 0
                Layout.fillWidth: true
                Layout.bottomMargin: 20
                spacing: 4
                Text {
                    text: qsTr("Install log")
                    color: theme.colors.fg
                    font.pixelSize: pane.fsBody
                    font.bold: true
                }
                Rectangle {
                    Layout.fillWidth: true
                    radius: theme.radius
                    color: theme.colors.bg
                    border.width: 1
                    border.color: theme.colors.border
                    implicitHeight: Math.min(190, Math.max(60, logTextItem.implicitHeight + 20))
                    Flickable {
                        id: logFlick
                        anchors.fill: parent
                        anchors.margins: 10
                        clip: true
                        contentHeight: logTextItem.implicitHeight
                        contentWidth: width
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: SlimScrollBar { }
                        TextEdit {
                            id: logTextItem
                            width: logFlick.width
                            readOnly: true
                            selectByMouse: true
                            text: pane.logText
                            color: theme.colors.fgMuted
                            font.family: pane.monoFamily
                            font.pixelSize: pane.fsSmall
                            wrapMode: Text.WrapAnywhere
                            onTextChanged: logFlick.contentY = Math.max(0, contentHeight - logFlick.height)
                        }
                    }
                }
            }
        }
    }
}
