import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Right-hand pane: everything known about the selected plugin, plus the actions.
Item {
    id: pane

    property var detail: ({})
    property string logText: ""
    property bool busy: false
    property string busyKind: ""
    property bool omarchyAvailable: true
    property string baseUrl: ""

    signal installRequested()
    signal removeRequested()
    signal updateRequested()
    signal closeRequested()

    readonly property bool isRegistry: detail.source === "registry"
    readonly property string image: (detail.detailImage && detail.detailImage.length) ? detail.detailImage
                                 : ((detail.thumbnail && detail.thumbnail.length) ? detail.thumbnail : "")

    readonly property var badges: {
        var b = [];
        if (detail.version) b.push("v" + detail.version);
        if (detail.kind) b.push(detail.kind);
        if (detail.categoryLabel || detail.category) b.push(detail.categoryLabel || detail.category);
        if (detail.license) b.push(detail.license);
        if (detail.stars > 0) b.push("★ " + detail.stars);
        if (detail.downloads > 0) b.push("↓ " + detail.downloads);
        if (detail.verification === "verified") b.push("已验证");
        else if (detail.verification === "unverified") b.push("未验证");
        else if (detail.verification === "registry") b.push("注册表");
        return b;
    }

    Rectangle {
        anchors.fill: parent
        color: theme.colors.bgAlt
    }

    ScrollView {
        id: scroll
        anchors.fill: parent
        clip: true
        contentWidth: availableWidth

        ColumnLayout {
            x: 18
            width: scroll.availableWidth - 36
            spacing: 12

            // ---- header -------------------------------------------------
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 16
                spacing: 8

                Text {
                    Layout.fillWidth: true
                    text: detail.name || ""
                    color: theme.colors.fg
                    font.pixelSize: 22
                    font.bold: true
                    wrapMode: Text.Wrap
                }
                Rectangle {
                    width: 28
                    height: 28
                    radius: 14
                    color: closeMouse.containsMouse ? theme.colors.chip : "transparent"
                    Text {
                        anchors.centerIn: parent
                        text: "✕"
                        color: theme.colors.fgMuted
                        font.pixelSize: 13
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
                font.pixelSize: 13
            }

            // ---- preview image ------------------------------------------
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(260, width * 0.62)
                visible: pane.image.length > 0
                radius: 12
                color: theme.colors.bg
                border.width: 1
                border.color: theme.colors.border
                clip: true

                Image {
                    anchors.fill: parent
                    anchors.margins: 1
                    source: pane.image
                    sourceSize.width: Math.round(pane.width * 2)
                    fillMode: Image.PreserveAspectFit
                    asynchronous: true
                    cache: true
                }
            }

            // ---- badges ---------------------------------------------------
            Flow {
                Layout.fillWidth: true
                spacing: 6
                Repeater {
                    model: pane.badges
                    Rectangle {
                        radius: 8
                        color: theme.colors.chip
                        width: badgeLabel.implicitWidth + 16
                        height: 24
                        Text {
                            id: badgeLabel
                            anchors.centerIn: parent
                            text: modelData
                            color: theme.colors.fgMuted
                            font.pixelSize: 11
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
                    visible: detail.installed !== true && detail.installable === true
                    Layout.preferredWidth: 116
                    Layout.preferredHeight: 38
                    radius: 10
                    color: pane.omarchyAvailable && !pane.busy
                           ? (installMouse.containsMouse ? theme.colors.accentHover : theme.colors.accent)
                           : theme.colors.chip
                    opacity: pane.omarchyAvailable && !pane.busy ? 1 : 0.6
                    Text {
                        anchors.centerIn: parent
                        text: qsTr("安装")
                        color: theme.colors.accentText
                        font.pixelSize: 14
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

                // Installed state: remove + update
                Rectangle {
                    visible: detail.installed === true
                    Layout.preferredWidth: 116
                    Layout.preferredHeight: 38
                    radius: 10
                    color: removeMouse.containsMouse ? theme.colors.dangerSoft : theme.colors.chip
                    border.width: 1
                    border.color: theme.colors.border
                    Text {
                        anchors.centerIn: parent
                        text: qsTr("卸载")
                        color: theme.colors.danger
                        font.pixelSize: 14
                        font.bold: true
                    }
                    MouseArea {
                        id: removeMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        enabled: !pane.busy && pane.omarchyAvailable
                        cursorShape: Qt.PointingHandCursor
                        onClicked: pane.removeRequested()
                    }
                }

                Rectangle {
                    visible: detail.installed === true && !pane.isRegistry
                    Layout.preferredWidth: 92
                    Layout.preferredHeight: 38
                    radius: 10
                    color: updateMouse.containsMouse ? theme.colors.cardHover : theme.colors.card
                    border.width: 1
                    border.color: theme.colors.border
                    Text {
                        anchors.centerIn: parent
                        text: qsTr("更新")
                        color: theme.colors.fg
                        font.pixelSize: 14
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
                    Layout.preferredWidth: 84
                    Layout.preferredHeight: 38
                    radius: 10
                    color: pageMouse.containsMouse ? theme.colors.cardHover : theme.colors.card
                    border.width: 1
                    border.color: theme.colors.border
                    Text {
                        anchors.centerIn: parent
                        text: qsTr("页面")
                        color: theme.colors.fg
                        font.pixelSize: 13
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
                    Layout.preferredWidth: 84
                    Layout.preferredHeight: 38
                    radius: 10
                    color: repoMouse.containsMouse ? theme.colors.cardHover : theme.colors.card
                    border.width: 1
                    border.color: theme.colors.border
                    Text {
                        anchors.centerIn: parent
                        text: qsTr("仓库")
                        color: theme.colors.fg
                        font.pixelSize: 13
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

            Text {
                Layout.fillWidth: true
                visible: !pane.omarchyAvailable
                text: qsTr("未检测到 omarchy 命令：这里只能浏览，安装/卸载需在 Omarchy (Arch Linux) 上进行。")
                color: theme.colors.fgDim
                font.pixelSize: 11
                wrapMode: Text.Wrap
            }

            // ---- not installable hint ----------------------------------------
            Rectangle {
                visible: detail.installable !== true && detail.installed !== true
                Layout.fillWidth: true
                radius: 10
                color: theme.colors.warnSoft
                implicitHeight: notInstallable.implicitHeight + 20
                Text {
                    id: notInstallable
                    anchors.fill: parent
                    anchors.margins: 10
                    text: (detail.installNote ? detail.installNote + "\n" : "") + qsTr("此条目不能一键安装，请按仓库说明手动设置。")
                    color: theme.colors.warn
                    font.pixelSize: 12
                    wrapMode: Text.Wrap
                }
            }

            // ---- notices (registry) -------------------------------------------
            Repeater {
                model: (detail.source === "registry" && detail.notices) ? detail.notices : []
                Rectangle {
                    Layout.fillWidth: true
                    radius: 10
                    color: modelData.tone === "danger" || modelData.tone === "error" ? theme.colors.dangerSoft : theme.colors.warnSoft
                    implicitHeight: noticeCol.implicitHeight + 20
                    ColumnLayout {
                        id: noticeCol
                        anchors.fill: parent
                        anchors.margins: 10
                        spacing: 3
                        Text {
                            text: modelData.title || modelData.kind || qsTr("提示")
                            color: modelData.tone === "danger" ? theme.colors.danger : theme.colors.warn
                            font.pixelSize: 13
                            font.bold: true
                        }
                        Text {
                            Layout.fillWidth: true
                            text: modelData.body || ""
                            color: theme.colors.fg
                            font.pixelSize: 12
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
                font.pixelSize: 13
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
                        radius: 8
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
                            font.pixelSize: 11
                        }
                    }
                }
            }

            // ---- install command --------------------------------------------------
            Rectangle {
                visible: (detail.installCommand || "").length > 0
                Layout.fillWidth: true
                radius: 10
                color: theme.colors.card
                border.width: 1
                border.color: theme.colors.border
                implicitHeight: cmdText.implicitHeight + 20
                TextEdit {
                    id: cmdText
                    anchors.fill: parent
                    anchors.margins: 10
                    readOnly: true
                    selectByMouse: true
                    text: "$ " + (detail.installCommand || "")
                    color: theme.colors.fgMuted
                    font.family: Qt.platform.os === "osx" ? "Menlo" : "monospace"
                    font.pixelSize: 12
                    wrapMode: Text.WrapAnywhere
                }
            }

            // ---- capabilities (registry) -------------------------------------------
            ColumnLayout {
                visible: detail.source === "registry" && !!detail.capabilities && !!detail.capabilities.rows
                         && detail.capabilities.rows.length > 0
                Layout.fillWidth: true
                spacing: 4
                Text {
                    text: qsTr("能力与访问")
                    color: theme.colors.fg
                    font.pixelSize: 13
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
                            font.pixelSize: 12
                            Layout.preferredWidth: 110
                        }
                        Text {
                            Layout.fillWidth: true
                            text: (modelData.items || []).join(", ")
                            color: modelData.code ? theme.colors.fg : theme.colors.fgMuted
                            font.family: modelData.code ? (Qt.platform.os === "osx" ? "Menlo" : "monospace") : Qt.application.font.family
                            font.pixelSize: 12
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
                    text: qsTr("版本")
                    color: theme.colors.fg
                    font.pixelSize: 13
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
                            font.pixelSize: 12
                        }
                        Text {
                            visible: !!modelData.yanked
                            text: qsTr("已撤回")
                            color: theme.colors.danger
                            font.pixelSize: 11
                        }
                        Item { Layout.fillWidth: true }
                        Text {
                            text: modelData.published_at ? String(modelData.published_at).slice(0, 10) : ""
                            color: theme.colors.fgDim
                            font.pixelSize: 11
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
                font.pixelSize: 13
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
                    text: qsTr("安装日志")
                    color: theme.colors.fg
                    font.pixelSize: 13
                    font.bold: true
                }
                Rectangle {
                    Layout.fillWidth: true
                    radius: 10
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
                        boundsBehavior: Flickable.StopAtBounds
                        TextEdit {
                            id: logTextItem
                            width: logFlick.width
                            readOnly: true
                            selectByMouse: true
                            text: pane.logText
                            color: theme.colors.fgMuted
                            font.family: Qt.platform.os === "osx" ? "Menlo" : "monospace"
                            font.pixelSize: 11
                            wrapMode: Text.WrapAnywhere
                            onTextChanged: logFlick.contentY = Math.max(0, contentHeight - logFlick.height)
                        }
                    }
                }
            }
        }
    }

    Rectangle {
        anchors.fill: parent
        color: "transparent"
        border.width: 0
    }
}
