import QtQuick

// Rounds off a 3D view that fills its panel to the edge: the corners outside the panel's
// curve are painted over in the colour around the panel, and its hairline drawn on top. A
// live 3D view cannot have round corners of its own without drawing every frame twice.
Item {
    id: root
    property QtObject theme
    readonly property real cornerRadius: theme && theme.radius3 !== undefined ? theme.radius3 : 8
    // Reaches past the square corner of the view, and stays within the gap between panels.
    readonly property real reach: Math.ceil(cornerRadius / 2)

    anchors.fill: parent
    z: 1

    Rectangle {
        anchors.fill: parent
        anchors.margins: -root.reach
        radius: root.cornerRadius + root.reach
        color: "transparent"
        border.width: root.reach
        border.color: root.theme ? root.theme.surface : "transparent"
    }
    Rectangle {
        anchors.fill: parent
        radius: root.cornerRadius
        color: "transparent"
        border.width: 1
        border.color: root.theme && root.theme.panelHairline !== undefined ? root.theme.panelHairline : "transparent"
    }
}
