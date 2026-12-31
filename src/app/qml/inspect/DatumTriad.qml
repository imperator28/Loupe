import QtQuick
import QtQuick3D

// A datum's X, Y and Z as arrows in the axes' colours, `length` long.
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

    // Takes the arrow, modelled along +Y, to the direction.
    function rotationTo(direction) {
        const d = direction.normalized()
        if (d.y > 0.999999) return Qt.quaternion(1, 0, 0, 0)
        if (d.y < -0.999999) return Qt.quaternion(0, 1, 0, 0)
        const axis = Qt.vector3d(d.z, 0, -d.x).normalized()
        const half = Math.acos(d.y) / 2
        return Qt.quaternion(Math.cos(half), axis.x * Math.sin(half), 0, axis.z * Math.sin(half))
    }

    component Paint: PrincipledMaterial {
        lighting: PrincipledMaterial.NoLighting
        opacity: root.strength
    }
    component Arrow: Node {
        id: arrow
        property color tint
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

    Model {
        source: "#Sphere"
        scale: Qt.vector3d(root.length * 0.0011, root.length * 0.0011, root.length * 0.0011)
        pickable: false
        materials: Paint { baseColor: root.centreColor }
    }
    Arrow { rotation: root.rotationTo(root.xAxis); tint: root.xColor }
    Arrow { rotation: root.rotationTo(root.yAxis); tint: root.yColor }
    Arrow { rotation: root.rotationTo(root.zAxis); tint: root.zColor }
}
