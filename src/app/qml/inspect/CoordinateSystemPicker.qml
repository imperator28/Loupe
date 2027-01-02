import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The panel's side of CoordinateSystemOverlay, for any tool that takes a plane or an axis:
// whose coordinate system the model shows, and its planes as buttons for the keyboard and
// for a plane seen edge-on. The viewport's overlay holds the state, so both always agree.
ColumnLayout {
    id: root

    property QtObject theme
    property Item viewport: null
    readonly property Item system: viewport && viewport.coordinateSystem ? viewport.coordinateSystem : null
    property bool planes: true
    // Whose it is, in words, under the choice.
    property bool named: true
    // The plane in use, by the axis square to it (0-2), or -1.
    property int activePlane: -1
    // Extra buttons after the three planes.
    default property alias extra: buttons.data
    signal planePicked(int axis)

    spacing: theme ? theme.spacing2 : 8

    ThemedSegmentedControl {
        objectName: "coordinateSystemSource"
        theme: root.theme
        Layout.fillWidth: true
        visible: root.system !== null && root.system.sources.length > 1
        model: root.system ? root.system.sources.map(function(source) { return source.title }) : []
        currentIndex: root.system ? Math.max(0, root.system.sources.findIndex(function(source) { return source.key === root.system.source })) : 0
        Accessible.name: qsTr("Coordinate system")
        onActivated: function(index) { root.system.choice = root.system.sources[index].key }
    }
    Label {
        objectName: "coordinateSystemName"
        Layout.fillWidth: true
        visible: root.named && root.system !== null
        text: !root.system ? ""
            : root.system.source !== "part" && root.system.sources.length < 2 ? qsTr("The model's planes. Select a part for its own.")
            : root.system.sharesModel ? qsTr("%1 has the model's coordinate system").arg(root.system.name)
            : root.system.name
        elide: Text.ElideRight
        color: root.theme ? root.theme.muted : "transparent"
        font.pixelSize: root.theme ? root.theme.fontCaption : 11
    }
    RowLayout {
        id: buttons
        Layout.fillWidth: true
        visible: root.planes
        spacing: 6
        Repeater {
            model: 3
            delegate: SymbolButton {
                required property int index
                objectName: "coordinatePlane" + ["X", "Y", "Z"][index]
                theme: root.theme
                glyph: ["planeYZ", "planeZX", "planeXY"][index]
                tint: root.theme ? [root.theme.axisX, root.theme.axisY, root.theme.axisZ][index] : "transparent"
                text: ["YZ", "ZX", "XY"][index]
                hint: qsTr("Square to %1. Or click the plane on the model.").arg(["X", "Y", "Z"][index])
                Accessible.name: qsTr("%1 plane").arg(text)
                selectedAppearance: root.activePlane === index
                onClicked: root.planePicked(index)
                onHoveredChanged: if (root.system) root.system.pointAt(hovered ? index : -1)
            }
        }
    }
}
