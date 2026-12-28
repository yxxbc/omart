import QtQuick
import QtQuick.Layouts

Rectangle {
    id: card

    property string title: ""
    property string subtitle: ""
    property string author: ""
    property string kindLabel: ""
    property bool installed: false
    property bool installable: true
    property string thumbnail: ""
    property string initials: ""
    property int stars: 0
    property bool selected: false
    property bool busy: false

    signal activated()

    readonly property bool hovered: mouse.containsMouse

    radius: 14
    color: selected ? theme.colors.accentSoft : (hovered ? theme.colors.cardHover : theme.colors.card)
    border.width: 1
    border.color: selected ? theme.colors.accent : theme.colors.border
    clip: true
    opacity: installable || installed ? 1.0 : 0.62

    Behavior on color { ColorAnimation { duration: 110 } }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            id: thumbBox
            Layout.fillWidth: true
            Layout.preferredHeight: Math.round(width * 0.54)
            color: theme.colors.bgAlt
            clip: true

            Image {
                id: thumb
                anchors.fill: parent
                source: card.thumbnail
                sourceSize.width: Math.round(card.width * 1.6)
                fillMode: Image.PreserveAspectCrop
                asynchronous: true
                cache: true
                visible: status === Image.Ready
            }
            Text {
                anchors.centerIn: parent
                visible: !thumb.visible
                text: card.initials.length ? card.initials : card.title.slice(0, 2).toUpperCase()
                color: theme.colors.fgDim
                font.pixelSize: 30
                font.bold: true
            }
            Rectangle {
                visible: card.installed
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: 8
                radius: 6
                color: theme.colors.ok
                opacity: 0.95
                width: installedText.implicitWidth + 14
                height: 20
                Text {
                    id: installedText
                    anchors.centerIn: parent
                    text: qsTr("已安装")
                    color: "#0b0c10"
                    font.pixelSize: 11
                    font.bold: true
                }
            }
            Rectangle {
                visible: !card.installable && !card.installed
                anchors.left: parent.left
                anchors.top: parent.top
                anchors.margins: 8
                radius: 6
                color: theme.colors.warn
                opacity: 0.92
                width: manualText.implicitWidth + 14
                height: 20
                Text {
                    id: manualText
                    anchors.centerIn: parent
                    text: qsTr("需手动安装")
                    color: "#171003"
                    font.pixelSize: 11
                    font.bold: true
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 12
            spacing: 3

            Text {
                Layout.fillWidth: true
                text: card.title
                color: theme.colors.fg
                font.pixelSize: 14
                font.bold: true
                elide: Text.ElideRight
                maximumLineCount: 1
            }
            Text {
                Layout.fillWidth: true
                visible: card.author.length > 0
                text: card.author
                color: theme.colors.fgMuted
                font.pixelSize: 11
                elide: Text.ElideRight
            }
            Text {
                Layout.fillWidth: true
                Layout.fillHeight: true
                text: card.subtitle
                color: theme.colors.fgMuted
                font.pixelSize: 12
                wrapMode: Text.Wrap
                elide: Text.ElideRight
                maximumLineCount: 2
                verticalAlignment: Text.AlignTop
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 6
                Text {
                    text: card.kindLabel
                    color: theme.colors.fgDim
                    font.pixelSize: 11
                    elide: Text.ElideRight
                    Layout.maximumWidth: card.width - 110
                }
                Item { Layout.fillWidth: true }
                Text {
                    visible: card.stars > 0
                    text: "★ " + card.stars
                    color: theme.colors.fgMuted
                    font.pixelSize: 11
                }
            }
        }
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: card.activated()
    }
}
