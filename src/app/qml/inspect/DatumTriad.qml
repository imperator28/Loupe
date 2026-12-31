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
        visible: root.arrows
        Model {
            source: "#Cylinder"
            y: root.length * 0.4
            scale: Qt.vector3d(root.length * 0.0004, root.length * 0.008, root.length * 0.0004)
            pickable: false
            materials: Paint { baseColor: arrow.tint }
        }
        Model {
            source: "#Cone"
            y: root.length * 0.8
            scale: Qt.vector3d(root.length * 0.0013, root.length * 0.002, root.length * 0.0013)
            pickable: false
            materials: Paint { baseColor: arrow.tint }
        }
    }
    // From the origin to 0.45 along each of the plane's two axes.
    component Plane: Model {
        property int normalAxis
        property color tint
        source: "#Rectangle"
        visible: root.planes
        scale: Qt.vector3d(root.length * 0.0045, root.length * 0.0045, 1)
        pickable: false
        materials: PrincipledMaterial {
            lighting: PrincipledMaterial.NoLighting
            cullMode: Material.NoCulling
            baseColor: tint
            opacity: root.activePlane === normalAxis ? 0.55 : 0.2
        }
    }

    Node {
        rotation: root.frame
        Model {
            source: "#Sphere"
            visible: root.arrows
            scale: Qt.vector3d(root.length * 0.0011, root.length * 0.0011, root.length * 0.0011)
            pickable: false
            materials: Paint { baseColor: root.centreColor }
        }
        Arrow { eulerRotation: Qt.vector3d(0, 0, -90); tint: root.xColor }
        Arrow { tint: root.yColor }
        Arrow { eulerRotation: Qt.vector3d(90, 0, 0); tint: root.zColor }
        Plane {
            normalAxis: 0; tint: root.xColor; eulerRotation: Qt.vector3d(0, 90, 0)
            position: Qt.vector3d(0, root.length * 0.225, root.length * 0.225)
        }
        Plane {
            normalAxis: 1; tint: root.yColor; eulerRotation: Qt.vector3d(90, 0, 0)
            position: Qt.vector3d(root.length * 0.225, 0, root.length * 0.225)
        }
        Plane {
            normalAxis: 2; tint: root.zColor
            position: Qt.vector3d(root.length * 0.225, root.length * 0.225, 0)
        }
    }
}
