import QtQuick

// Tiny rotating glyph used for "working" feedback (installer busy, loading,
// cards that are being installed).
Item {
    id: sp

    property bool running: true
    property color color: theme.colors.accent
    property int glyphSize: theme.textSize + 2

    implicitWidth: glyphSize
    implicitHeight: glyphSize

    Text {
        anchors.centerIn: parent
        text: "⟳"
        color: sp.color
        font.pixelSize: sp.glyphSize
        font.bold: true
        transformOrigin: Item.Center
        opacity: sp.running ? 1 : 0.45

        RotationAnimator on rotation {
            from: 0
            to: 360
            duration: 900
            loops: Animation.Infinite
            running: sp.running && sp.visible
        }
    }
}
