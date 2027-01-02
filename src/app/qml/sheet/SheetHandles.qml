import QtQuick
import QtQuick.Controls
import "../inspect"

// The selection's handles. They only show where it can be taken: the drawing itself has the
// pointer, so that a drag goes on past them.
Item {
    id: root

    required property QtObject theme
    required property var view
    property string readout
    property point pointer
    // How large a shape is, under it.
    property var measures: ({})

    Repeater {
        // By number: the handles stay while they move.
        model: root.view.grips.length
        delegate: Item {
            id: grip
            required property int index
            readonly property var at: root.view.grips[index] ?? ({ kind: "", x: 0, y: 0, turn: 0, lit: false })
            readonly property string kind: at.kind
            objectName: "sheetGrip-" + kind
            x: at.x
            y: at.y
            rotation: at.turn
            Rectangle {
                readonly property bool square: grip.kind === "corner" || grip.kind === "side"
                readonly property real size: grip.kind === "turn" ? 20 : square ? 9 : grip.kind === "node" || grip.kind === "place" ? 10 : 8
                anchors.centerIn: parent
                width: size
                height: size
                radius: square ? 2 : size / 2
                antialiasing: true
                color: grip.at.lit || grip.kind === "handle" ? root.theme.accent : grip.kind === "between" ? root.theme.viewportToolbarActive : root.theme.surface3
                // The arrow that goes round is a ring of its own.
                border.width: grip.kind === "turn" ? 0 : 1.5
                border.color: root.theme.accent
                ToolIcon {
                    visible: grip.kind === "turn"
                    anchors.centerIn: parent
                    width: 18
                    height: 18
                    strokeWidth: 1.5
                    name: "styleTurn"
                    color: grip.at.lit ? root.theme.accentForeground : root.theme.accent
                }
                // The dot in the middle of a corner's handle, as everywhere else it is a radius.
                Rectangle { visible: grip.kind === "radius"; anchors.centerIn: parent; width: 2; height: 2; radius: 1; color: root.theme.accent }
            }
        }
    }

    Rectangle {
        objectName: "sheetMeasures"
        readonly property point at: root.measures.text !== undefined && root.view.revision >= 0 ? root.view.toScreen(root.measures.x, root.measures.y) : Qt.point(0, 0)
        visible: root.measures.text !== undefined && root.readout.length === 0
        x: Math.round(at.x - width / 2)
        y: Math.round(at.y + 12)
        width: size.implicitWidth + 12
        height: size.implicitHeight + 6
        radius: root.theme.radius1
        color: root.theme.accent
        Label {
            id: size
            anchors.centerIn: parent
            text: root.measures.text ?? ""
            color: root.theme.accentForeground
            font.pixelSize: root.theme.fontCaption
            font.features: { "tnum": 1 }
        }
    }

    // How large, or how far turned, while it is dragged.
    Rectangle {
        objectName: "sheetReadout"
        visible: root.readout.length > 0
        x: Math.max(4, Math.min(root.width - width - 4, root.pointer.x + 16))
        y: Math.max(4, Math.min(root.height - height - 4, root.pointer.y + 18))
        width: value.implicitWidth + 12
        height: value.implicitHeight + 6
        radius: root.theme.radius1
        color: root.theme.surface3
        border.color: root.theme.border
        Label {
            id: value
            anchors.centerIn: parent
            text: root.readout
            color: root.theme.foreground
            font.pixelSize: root.theme.fontCaption
            font.features: { "tnum": 1 }
        }
    }
}
