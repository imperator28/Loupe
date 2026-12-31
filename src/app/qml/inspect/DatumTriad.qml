import QtQuick
import QtQuick3D

// A coordinate system as CAD tools draw one: X, Y and Z as arrows in the axes' colours,
// `length` long, and a small square in each of its planes.
Node {
    id: root

    property vector3d xAxis: Qt.vector3d(1, 0, 0)
    property vector3d yAxis: Qt.vector3d(0, 1, 0)
    property vector3d zAxis: Qt.vector3d(0, 0, 1)
    property real length: 1
    property color xColor: "transparent"
    property color yColor: "transparent"
    property color zColor: "transparent"
    property color centreColor: "transparent"
    property real strength: 1
    property bool arrows: true
    property bool planes: false
    // The plane being defined, by the axis square to it (0-2): drawn stronger.
    property int activePlane: -1
    // The arrow under the pointer (0-2), or -1, drawn thicker.
    property int activeArrow: -1
    property bool centre: true
    // How far each plane's square reaches along its axes, and where it starts, of `length`.
    property real planeFrom: 0
    property real planeTo: 0.45
    property real planeOpacity: 0.2
    property real activePlaneOpacity: 0.55

    // The turn that takes X, Y and Z to the three axes.
    readonly property quaternion frame: {
        const x = xAxis, y = yAxis, z = zAxis
        const trace = x.x + y.y + z.z
        if (trace > 0) {
            const s = Math.sqrt(trace + 1) * 2
            return Qt.quaternion(s / 4, (y.z - z.y) / s, (z.x - x.z) / s, (x.y - y.x) / s)
        }
        if (x.x > y.y && x.x > z.z) {
            const s = Math.sqrt(1 + x.x - y.y - z.z) * 2
            return Qt.quaternion((y.z - z.y) / s, s / 4, (y.x + x.y) / s, (z.x + x.z) / s)
        }
        if (y.y > z.z) {
            const s = Math.sqrt(1 + y.y - x.x - z.z) * 2
            return Qt.quaternion((z.x - x.z) / s, (y.x + x.y) / s, s / 4, (z.y + y.z) / s)
        }
        const s = Math.sqrt(1 + z.z - x.x - y.y) * 2
        return Qt.quaternion((x.y - y.x) / s, (z.x + x.z) / s, (z.y + y.z) / s, s / 4)
    }

    component Paint: PrincipledMaterial {
        lighting: PrincipledMaterial.NoLighting
        opacity: root.strength
    }
    // Modelled along +Y and turned onto its axis.
    component Arrow: Node {
        id: arrow
        property color tint
        property int axis
        readonly property real thick: root.activeArrow === axis ? 1.8 : 1
        visible: root.arrows
        Model {
            source: "#Cylinder"
            y: root.length * 0.4
            scale: Qt.vector3d(root.length * 0.0004 * arrow.thick, root.length * 0.008, root.length * 0.0004 * arrow.thick)
            pickable: false
            materials: Paint { baseColor: arrow.tint }
        }
        Model {
            source: "#Cone"
            y: root.length * 0.8
            scale: Qt.vector3d(root.length * 0.0013 * Math.sqrt(arrow.thick), root.length * 0.002, root.length * 0.0013 * Math.sqrt(arrow.thick))
            pickable: false
            materials: Paint { baseColor: arrow.tint }
        }
    }
    component Plane: Model {
        property int normalAxis
        property color tint
        source: "#Rectangle"
        visible: root.planes
        scale: Qt.vector3d(root.length * (root.planeTo - root.planeFrom) * 0.01, root.length * (root.planeTo - root.planeFrom) * 0.01, 1)
        pickable: false
        materials: PrincipledMaterial {
            lighting: PrincipledMaterial.NoLighting
            cullMode: Material.NoCulling
            baseColor: tint
            opacity: root.activePlane === normalAxis ? root.activePlaneOpacity : root.planeOpacity
        }
    }

    readonly property real planeMiddle: length * (planeFrom + planeTo) / 2

    Node {
        rotation: root.frame
        Model {
            source: "#Sphere"
            visible: root.arrows && root.centre
            scale: Qt.vector3d(root.length * 0.0011, root.length * 0.0011, root.length * 0.0011)
            pickable: false
            materials: Paint { baseColor: root.centreColor }
        }
        Arrow { axis: 0; eulerRotation: Qt.vector3d(0, 0, -90); tint: root.xColor }
        Arrow { axis: 1; tint: root.yColor }
        Arrow { axis: 2; eulerRotation: Qt.vector3d(90, 0, 0); tint: root.zColor }
        Plane {
            normalAxis: 0; tint: root.xColor; eulerRotation: Qt.vector3d(0, 90, 0)
            position: Qt.vector3d(0, root.planeMiddle, root.planeMiddle)
        }
        Plane {
            normalAxis: 1; tint: root.yColor; eulerRotation: Qt.vector3d(90, 0, 0)
            position: Qt.vector3d(root.planeMiddle, 0, root.planeMiddle)
        }
        Plane {
            normalAxis: 2; tint: root.zColor
            position: Qt.vector3d(root.planeMiddle, root.planeMiddle, 0)
        }
    }
}
