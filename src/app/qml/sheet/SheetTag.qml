import QtQuick
import QtQuick.Controls

// A measurement's value on the drawing, beside where it was measured: `at`, in pixels. One
// that is kept can be dragged out of the way, with a line back to its place; a double click
// puts it back.
Item {
    id: root
    required property QtObject theme
    property string text
    property color color: "transparent"
    property point at
    property point offset: Qt.point(0, 0)
    property bool draggable: false
    signal moved(real x, real y)

    readonly property point shift: drag.active ? Qt.point(offset.x + drag.activeTranslation.x, offset.y + drag.activeTranslation.y) : offset
    readonly property bool away: Math.abs(shift.x) + Math.abs(shift.y) > 0.5

    anchors.fill: parent
    visible: text.length > 0 && at.x > 0 && at.y > 0 && at.x < width && at.y < height

    // Back to where it was measured, once moved.
    Rectangle {
        readonly property real dx: card.x + card.width / 2 - root.at.x
        readonly property real dy: card.y + card.height / 2 - root.at.y
        visible: root.away
        x: root.at.x
        y: root.at.y - 0.5
        width: Math.hypot(dx, dy)
        height: 1
        color: root.color
        antialiasing: true
        transformOrigin: Item.Left
        rotation: Math.atan2(dy, dx) * 180 / Math.PI
    }
    Rectangle {
        id: card
        objectName: root.objectName + "Card"
        x: Math.round(Math.max(8, Math.min(root.width - width - 8, root.at.x + 12 + root.shift.x)))
        y: Math.round(Math.max(8, Math.min(root.height - height - 8, root.at.y - height - 10 + root.shift.y)))
        width: label.implicitWidth + 2 * root.theme.spacing2
        height: label.implicitHeight + 2 * root.theme.spacing1
        radius: root.theme.radius1
        color: root.theme.surface3
        border.color: root.color
        Label {
            id: label
            anchors.centerIn: parent
            text: root.text
            color: root.theme.foreground
            font.weight: Font.DemiBold
            font.features: { "tnum": 1 }
        }
        HoverHandler { enabled: root.draggable; cursorShape: Qt.SizeAllCursor }
        TapHandler {
            enabled: root.draggable
            gesturePolicy: TapHandler.ReleaseWithinBounds
            onDoubleTapped: root.moved(0, 0)
        }
        DragHandler {
            id: drag
            enabled: root.draggable
            target: null
            onActiveChanged: if (!active) root.moved(root.offset.x + activeTranslation.x, root.offset.y + activeTranslation.y)
        }
    }
}
