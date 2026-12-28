import QtQuick
import QtQuick.Controls

// Slim, unobtrusive scrollbar drawn in the Omarchy theme colours. Used as the
// attached ScrollBar.vertical for the grid, the sidebar, the detail pane and
// the install log so nothing falls back to the stock Basic look.
ScrollBar {
    id: sb

    policy: ScrollBar.AsNeeded
    minimumSize: 0.06
    padding: 0
    hoverEnabled: true

    contentItem: Rectangle {
        implicitWidth: 6
        implicitHeight: 6
        radius: 3
        color: sb.pressed ? theme.colors.fgMuted
             : (sb.hovered ? theme.colors.fgDim : theme.colors.borderStrong)
        opacity: sb.size < 0.999 ? 1 : 0

        Behavior on color { ColorAnimation { duration: 100 } }
        Behavior on opacity { NumberAnimation { duration: 140 } }
    }

    background: Item {
        implicitWidth: 6
        implicitHeight: 6
    }
}
