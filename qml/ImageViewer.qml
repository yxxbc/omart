import QtQuick

// Reusable zoomable image viewer.
//
// The picture is decoded once (asynchronously) and kept at its natural pixel
// size; zoom and pan are pure scene-graph transforms on that one texture
// (`scale` plus x/y on the Image), so no frame re-decodes or re-layouts
// anything. `smooth` + `mipmap` keep a zoomed-out large image crisp.
//
// Controls:
//   mouse wheel        zoom around the pointer
//   drag               pan while the zoomed image is larger than the box
//   double-click       toggle fit <-> 100%
//   button strip       -  zoom readout  +  [Fit] [1:1]
//   keyboard (focused) + - 0 (fit) 1 (100%)   (Tab hands the keyboard back)
//
// `fitted` means "follow the box": the scale is then min(boxW/imageW,
// boxH/imageH) and is recomputed whenever the box or the image changes size.
// Zooming is clamped to [minZoom = min(fit, 1), maxZoom = max(4, fit)] and pan
// is clamped so the image never leaves the box (it is centred on any axis
// where it is smaller than the box). `source` changes and reset() go back to
// the fitted, centred state.
Item {
    id: viewer

    // ---- public API ------------------------------------------------------
    property string source: ""
    // Fitted mode follows the box; customZoom (relative to natural pixels,
    // 1 = 100%) is used as soon as the user zooms.
    property bool fitted: true
    property real customZoom: 1

    readonly property bool ready: image.status === Image.Ready
    readonly property real zoom: fitted ? fitScale : customZoom
    // Integer percentage for the readout (1.0 == natural size).
    readonly property int zoomPercent: Math.round(zoom * 100)
    readonly property bool canPan: maxPanX > 0.5 || maxPanY > 0.5
    readonly property bool canZoomIn: ready && zoom < maxZoom - 0.0001
    readonly property bool canZoomOut: ready && zoom > minZoom + 0.0001

    // Tab while focused: the owner (the detail card) takes the keyboard back.
    signal focusReturnRequested()

    clip: true
    implicitHeight: 240

    // Natural size of the decoded image (0 until it is ready).
    readonly property real natW: ready ? image.implicitWidth : 0
    readonly property real natH: ready ? image.implicitHeight : 0
    readonly property real boxW: viewport.width
    readonly property real boxH: viewport.height

    readonly property real fitScale: (natW > 0 && natH > 0 && boxW > 0 && boxH > 0)
                                     ? Math.min(boxW / natW, boxH / natH) : 1
    // Zoom out never goes below the fitted size (unless the image is smaller
    // than the box, where 100% is a legitimate lower bound).
    readonly property real minZoom: Math.min(fitScale, 1)
    readonly property real maxZoom: Math.max(4, fitScale)

    // Scaled image size in box coordinates.
    readonly property real scaledW: natW * zoom
    readonly property real scaledH: natH * zoom

    // Pan is stored as an offset from the centred position, clamped to the
    // slack the scaled image has over the box on each axis.
    property real panX: 0
    property real panY: 0
    readonly property real maxPanX: Math.max(0, (scaledW - boxW) / 2)
    readonly property real maxPanY: Math.max(0, (scaledH - boxH) / 2)
    readonly property real imageX: (boxW - scaledW) / 2 + Math.max(-maxPanX, Math.min(maxPanX, panX))
    readonly property real imageY: (boxH - scaledH) / 2 + Math.max(-maxPanY, Math.min(maxPanY, panY))

    readonly property string monoFamily: Qt.platform.os === "osx" ? "Menlo" : "monospace"

    // ---- zoom / pan API ---------------------------------------------------
    // Zoom to `target` keeping the image point under (mx, my) in place.
    function zoomAt(target, mx, my) {
        if (!ready)
            return;
        var s = Math.max(minZoom, Math.min(maxZoom, target));
        var cur = zoom;
        // Image pixel under the pointer now and where that pixel must land.
        var u = (mx - imageX) / cur;
        var v = (my - imageY) / cur;
        var nx = mx - u * s;
        var ny = my - v * s;
        var bx = (boxW - natW * s) / 2;
        var by = (boxH - natH * s) / 2;
        var lx = Math.max(0, (natW * s - boxW) / 2);
        var ly = Math.max(0, (natH * s - boxH) / 2);
        fitted = false;
        customZoom = s;
        panX = Math.max(-lx, Math.min(lx, nx - bx));
        panY = Math.max(-ly, Math.min(ly, ny - by));
    }

    function zoomBy(factor, mx, my) {
        zoomAt(zoom * factor, mx, my);
    }

    // Buttons and keyboard zoom around the centre of the box.
    function zoomIn() {
        zoomBy(1.25, boxW / 2, boxH / 2);
    }

    function zoomOut() {
        zoomBy(0.8, boxW / 2, boxH / 2);
    }

    function fit() {
        fitted = true;
        panX = 0;
        panY = 0;
    }

    function actualSize() {
        zoomAt(1, boxW / 2, boxH / 2);
    }

    function toggleZoom(mx, my) {
        if (fitted)
            zoomAt(1, mx, my);
        else
            fit();
    }

    function panBy(dx, dy) {
        panX = Math.max(-maxPanX, Math.min(maxPanX, panX + dx));
        panY = Math.max(-maxPanY, Math.min(maxPanY, panY + dy));
    }

    function reset() {
        fitted = true;
        customZoom = 1;
        panX = 0;
        panY = 0;
    }

    // A new picture, or the viewer being shown again: start from the fit.
    onSourceChanged: reset()
    onVisibleChanged: reset()

    Keys.onPressed: function(event) {
        var k = event.key;
        if (k === Qt.Key_Plus || k === Qt.Key_Equal) {
            viewer.zoomIn();
            event.accepted = true;
        } else if (k === Qt.Key_Minus || k === Qt.Key_Underscore) {
            viewer.zoomOut();
            event.accepted = true;
        } else if (k === Qt.Key_0) {
            viewer.fit();
            event.accepted = true;
        } else if (k === Qt.Key_1) {
            viewer.actualSize();
            event.accepted = true;
        }
    }
    Keys.onTabPressed: function(event) {
        event.accepted = true;
        viewer.focusReturnRequested();
    }
    Keys.onBacktabPressed: function(event) {
        event.accepted = true;
        viewer.focusReturnRequested();
    }

    // ---- frame -------------------------------------------------------------
    Rectangle {
        anchors.fill: parent
        radius: theme.radius
        color: theme.colors.bg
        border.width: 1
        border.color: theme.colors.border
    }

    // Everything visual is clipped to the inside of the frame, so zoomed or
    // panned content can never spill over the card.
    Item {
        id: viewport
        anchors.fill: parent
        anchors.margins: 1
        clip: true

        // Natural pixel size; `scale` + x/y are scene-graph transforms only.
        Image {
            id: image
            x: viewer.imageX
            y: viewer.imageY
            scale: viewer.zoom
            transformOrigin: Item.TopLeft
            source: viewer.source
            asynchronous: true
            cache: true
            smooth: true
            mipmap: true
            fillMode: Image.Stretch
            visible: viewer.ready
        }

        // small placeholder until the image has been decoded (or if it failed)
        Rectangle {
            anchors.centerIn: parent
            visible: !viewer.ready
            width: placeText.implicitWidth + 24
            height: placeText.implicitHeight + 12
            radius: Math.min(4, theme.radius)
            color: theme.colors.chip
            border.width: 1
            border.color: theme.colors.border
            Text {
                id: placeText
                anchors.centerIn: parent
                text: image.status === Image.Error ? qsTr("no preview") : qsTr("image")
                color: theme.colors.fgDim
                font.pixelSize: theme.textSize - 1
            }
        }

        // wheel zoom / drag pan / double-click toggle
        MouseArea {
            id: gestureArea
            anchors.fill: parent
            acceptedButtons: Qt.LeftButton
            hoverEnabled: true
            cursorShape: viewer.canPan ? (pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor) : Qt.ArrowCursor

            property real lastX: 0
            property real lastY: 0
            property bool dragging: false

            onPressed: function(mouse) {
                viewer.forceActiveFocus();
                lastX = mouse.x;
                lastY = mouse.y;
                dragging = viewer.canPan;
            }
            onPositionChanged: function(mouse) {
                if (!dragging)
                    return;
                viewer.panBy(mouse.x - lastX, mouse.y - lastY);
                lastX = mouse.x;
                lastY = mouse.y;
            }
            onReleased: dragging = false
            onCanceled: dragging = false
            onDoubleClicked: function(mouse) {
                viewer.toggleZoom(mouse.x, mouse.y);
            }
            onWheel: function(wheel) {
                var delta = wheel.angleDelta.y || wheel.pixelDelta.y;
                if (delta !== 0)
                    viewer.zoomBy(Math.pow(1.0015, delta), wheel.x, wheel.y);
                wheel.accepted = true;
            }
        }

        // ---- zoom controls ------------------------------------------------
        Rectangle {
            id: controlBar
            objectName: "viewerControls"
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: 8
            width: controlRow.implicitWidth + 12
            height: 30
            radius: Math.min(4, theme.radius)
            color: theme.colors.bgAlt
            border.width: 1
            border.color: theme.colors.border
            visible: viewer.ready

            Row {
                id: controlRow
                anchors.centerIn: parent
                spacing: 2

                ToolButton {
                    objectName: "viewerZoomOut"
                    label: "−"
                    enabled: viewer.canZoomOut
                    onClicked: viewer.zoomOut()
                }
                Item {
                    width: 44
                    height: 22
                    Text {
                        anchors.centerIn: parent
                        text: viewer.zoomPercent + "%"
                        color: theme.colors.fg
                        font.family: viewer.monoFamily
                        font.pixelSize: theme.textSize - 1
                    }
                }
                ToolButton {
                    objectName: "viewerZoomIn"
                    label: "+"
                    enabled: viewer.canZoomIn
                    onClicked: viewer.zoomIn()
                }
                Item { width: 6; height: 1 }
                ToolButton {
                    objectName: "viewerFit"
                    label: qsTr("Fit")
                    active: viewer.fitted
                    onClicked: viewer.fit()
                }
                ToolButton {
                    objectName: "viewerActual"
                    label: qsTr("1:1")
                    active: !viewer.fitted && Math.abs(viewer.zoom - 1) < 0.005
                    onClicked: viewer.actualSize()
                }
            }
        }
    }

    // Compact text button for the control strip.
    component ToolButton: Rectangle {
        id: button

        property string label: ""
        property bool active: false
        signal clicked()

        readonly property bool hovered: buttonMouse.containsMouse

        width: Math.max(24, buttonLabel.implicitWidth + 14)
        height: 22
        radius: Math.min(4, theme.radius)
        color: active ? theme.colors.accent
             : ((hovered && enabled) ? theme.colors.chip : "transparent")
        opacity: enabled ? 1 : 0.45

        Text {
            id: buttonLabel
            anchors.centerIn: parent
            text: button.label
            color: button.active ? theme.colors.accentText
                 : ((button.hovered && button.enabled) ? theme.colors.fg : theme.colors.fgMuted)
            font.pixelSize: theme.textSize - 1
            font.bold: button.active
        }
        MouseArea {
            id: buttonMouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: button.clicked()
        }
    }
}
