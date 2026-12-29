import QtQuick
import QtQuick.Layouts

// One plugin tile in the grid. `selected` follows the keyboard cursor
// (GridView.currentIndex); `opened` marks the plugin whose floating detail
// card is open.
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
    property int downloads: 0
    property real rating: 0
    property bool selected: false
    property bool opened: false
    property bool busy: false

    signal activated()

    readonly property bool hovered: mouse.containsMouse

    function compactNumber(n) {
        if (n >= 1000000)
            return (n / 1000000).toFixed(n >= 10000000 ? 0 : 1) + "M";
        if (n >= 10000)
            return (n / 1000).toFixed(n >= 100000 ? 0 : 1) + "k";
        return String(n);
    }

    // Registry entries often have no repo stars but do have a rating and a
    // download count, so show whichever metrics actually exist.
    readonly property string ratingText: rating > 0 ? "★ " + rating.toFixed(1) : ""
    readonly property string starsText: stars > 0 ? "★ " + compactNumber(stars) : ""
    readonly property string downloadsText: downloads > 0 ? "↓ " + compactNumber(downloads) : ""

    radius: theme.radius
    color: selected ? theme.colors.accentSoft
         : (opened ? theme.colors.card : (hovered ? theme.colors.cardHover : theme.colors.card))
    border.width: 0
    clip: true
    opacity: installable || installed ? 1.0 : 0.62

    Behavior on color { ColorAnimation { duration: 110 } }

    // The ring is painted on top of the content so the selection is visible even
    // when the thumbnail fills the top of the card.
    Rectangle {
        anchors.fill: parent
        z: 2
        radius: card.radius
        color: "transparent"
        border.width: card.selected ? 2 : 1
        border.color: (card.selected || card.opened) ? theme.colors.accent
                      : (card.hovered ? theme.colors.borderStrong : theme.colors.border)

        Behavior on border.color { ColorAnimation { duration: 110 } }
    }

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
                font.pixelSize: theme.textSize + 18
                font.bold: true
            }
            // installer busy for this card
            Rectangle {
                visible: card.busy
                anchors.centerIn: parent
                width: 34
                height: 34
                radius: width / 2
                color: theme.colors.bg
                opacity: 0.86
                Spinner {
                    anchors.centerIn: parent
                    running: card.busy
                    glyphSize: theme.textSize + 6
                    color: theme.colors.accent
                }
            }
            Rectangle {
                visible: card.installed
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: 8
                radius: Math.min(4, theme.radius)
                color: theme.colors.ok
                opacity: 0.95
                width: installedText.implicitWidth + 14
                height: 20
                Text {
                    id: installedText
                    anchors.centerIn: parent
                    text: qsTr("Installed")
                    color: "#0b0c10"
                    font.pixelSize: theme.textSize - 1
                    font.bold: true
                }
            }
            Rectangle {
                visible: !card.installable && !card.installed
                anchors.left: parent.left
                anchors.top: parent.top
                anchors.margins: 8
                radius: Math.min(4, theme.radius)
                color: theme.colors.warn
                opacity: 0.92
                width: manualText.implicitWidth + 14
                height: 20
                Text {
                    id: manualText
                    anchors.centerIn: parent
                    text: qsTr("Manual install")
                    color: "#171003"
                    font.pixelSize: theme.textSize - 1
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
                font.pixelSize: theme.textSize + 2
                font.bold: true
                elide: Text.ElideRight
                maximumLineCount: 1
            }
            Text {
                Layout.fillWidth: true
                visible: card.author.length > 0
                text: card.author
                color: theme.colors.fgMuted
                font.pixelSize: theme.textSize - 1
                elide: Text.ElideRight
            }
            Text {
                Layout.fillWidth: true
                Layout.fillHeight: true
                text: card.subtitle
                color: theme.colors.fgMuted
                font.pixelSize: theme.textSize
                wrapMode: Text.Wrap
                elide: Text.ElideRight
                maximumLineCount: 2
                verticalAlignment: Text.AlignTop
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Text {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: card.kindLabel
                    color: theme.colors.fgDim
                    font.pixelSize: theme.textSize - 1
                    elide: Text.ElideRight
                }
                Text {
                    visible: card.downloads > 0
                    text: card.downloadsText
                    color: theme.colors.fgMuted
                    font.pixelSize: theme.textSize - 1
                }
                Text {
                    visible: card.rating > 0
                    text: card.ratingText
                    color: theme.colors.fgMuted
                    font.pixelSize: theme.textSize - 1
                }
                Text {
                    visible: card.rating <= 0 && card.stars > 0
                    text: card.starsText
                    color: theme.colors.fgMuted
                    font.pixelSize: theme.textSize - 1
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
