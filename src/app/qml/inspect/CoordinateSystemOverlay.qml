import QtQuick
import QtQuick.Controls.Basic
import QtQuick3D

// The one coordinate-system selector, over the model: the file's own system, or the selected
// part's, with planes, axes and an origin to click. Section, Datum, the exploded view's pivot
// and Measure all pick through it, as they pick faces and edges through measureCandidateAt.
Item {
    id: root

    // The StepViewport it lies over, and its camera.
    property Item viewport
    property QtObject navigation
    property QtObject theme
    readonly property QtObject controller: viewport ? viewport.controller : null

    // What the tool in use takes: any of "plane", "axis" and "origin".
    property var accepts: []
    property bool shown: false
    // The plane in use, by the axis square to it (0-2), or -1: drawn stronger.
    property int activePlane: -1

    // Whose system: "auto" is the selected part's, else the model's. A choice made by hand
    // stands until another part is selected.
    property string choice: "auto"
    readonly property string partId: controller && controller.selectedNodeIds.length > 0 ? controller.activeNodeId : ""
    onPartIdChanged: choice = "auto"
    readonly property var part: {
        // Read again when a part is renamed.
        const edits = editor ? editor.revision : 0
        const frame = partId.length > 0 && edits >= 0 && controller.partFrame ? controller.partFrame(partId) : null
        return frame && frame.name !== undefined ? frame : null
    }
    readonly property QtObject editor: controller && controller.assemblyEditor ? controller.assemblyEditor : null
    property bool offerDatum: true
    readonly property var sources: {
        const list = [{ key: "model", title: qsTr("Model") }]
        if (part) list.push({ key: "part", title: qsTr("Selected part") })
        if (offerDatum && editor && editor.datumSet) list.push({ key: "datum", title: qsTr("Datum") })
        return list
    }
    readonly property string source: {
        if (sources.some(function(entry) { return entry.key === root.choice })) return choice
        return part ? "part" : "model"
    }
    readonly property bool sharesModel: source === "part" && part !== null && part.own === false
    readonly property string name: source === "part" ? part.name : source === "datum" ? qsTr("Datum") : qsTr("Model")

    // {origin, x, y, z} as the file places it, before any exploded move.
    readonly property var assembledFrame: {
        if (source === "datum")
            return { origin: editor.datumOrigin, x: editor.datumX, y: editor.datumY, z: editor.datumZ }
        if (source === "part") return framed(part.position, part.rotation)
        return framed(Qt.vector3d(0, 0, 0), Qt.quaternion(1, 0, 0, 0))
    }
    // ... and where it is on screen: a part's goes with the part.
    readonly property var frame: {
        const explode = viewport ? viewport.explode : null
        if (source !== "part" || !explode || explode.revision < 0 || !viewport.explodedLayoutEnabled) return assembledFrame
        const turn = explode.displayedRotation(partId)
        return framed(explode.displayedPosition(partId).plus(turn.times(part.position)), turn.times(part.rotation))
    }
    function framed(position, rotation) {
        return { origin: position, x: rotation.times(Qt.vector3d(1, 0, 0)), y: rotation.times(Qt.vector3d(0, 1, 0)),
                 z: rotation.times(Qt.vector3d(0, 0, 1)) }
    }
    function axisOf(frame, axis) { return axis === 0 ? frame.x : axis === 1 ? frame.y : frame.z }
    function planeName(axis) { return ["YZ", "ZX", "XY"][axis] }
    function planeLabel(axis) {
        return source === "model" ? qsTr("%1 plane").arg(planeName(axis)) : qsTr("%1, %2 plane").arg(name).arg(planeName(axis))
    }

    // What the system belongs to, as shown: for where to draw it, and where a cut would miss.
    readonly property var bounds: shown && viewport ? viewport.boundsOfSystem(source === "part" ? partId : "") : null
    // Files often have an origin far from the part. The axes are then drawn on the part itself,
    // without the origin, which is not there.
    readonly property bool away: {
        if (!bounds) return false
        const low = bounds.minimum
        const high = bounds.maximum
        const margin = high.minus(low).length() * 0.25
        const at = frame.origin
        return at.x < low.x - margin || at.y < low.y - margin || at.z < low.z - margin
            || at.x > high.x + margin || at.y > high.y + margin || at.z > high.z + margin
    }
    readonly property vector3d anchor: away ? bounds.minimum.plus(bounds.maximum).times(0.5) : frame.origin
    // Where along a plane's normal, from the origin, a cut goes: through the origin, or through
    // the middle of what is cut when the origin's own plane would miss it.
    function cutOffset(axis) {
        const box = bounds ? bounds : viewport.boundsOfSystem(source === "part" ? partId : "")
        if (!box) return 0
        const normal = axisOf(frame, axis)
        const half = box.maximum.minus(box.minimum).times(0.5)
        const middle = box.minimum.plus(box.maximum).times(0.5).minus(frame.origin).dotProduct(normal)
        const reach = Math.abs(normal.x) * half.x + Math.abs(normal.y) * half.y + Math.abs(normal.z) * half.z
        return Math.abs(middle) < reach * 0.98 ? 0 : middle
    }

    readonly property real pixels: 112
    readonly property real length: shown ? viewport.worldPerPixelAt(anchor) * pixels : 1
    readonly property real planeFrom: 0.12
    readonly property real planeTo: 0.62

    // {kind: "plane" | "axis" | "origin", axis, direction, origin} under the pointer.
    property var hovered: null
    onShownChanged: if (!shown) hovered = null
    onAcceptsChanged: hovered = null
    property int pointedPlane: -1
    function pointAt(axis) { pointedPlane = axis }

    function takes(kind) { return accepts.indexOf(kind) >= 0 }
    // The origin first, then the arrows, then the nearest plane: small things over large ones.
    function hitAt(x, y) {
        if (!shown || accepts.length === 0 || scene.width <= 0) return null
        const found = function(kind, axis) {
            return { kind: kind, axis: axis, direction: axis < 0 ? null : root.axisOf(root.frame, axis), origin: root.frame.origin }
        }
        const reach = viewport.touchInput ? 18 : 9
        const centre = scene.mapFrom3DScene(anchor)
        if (takes("origin") && !away && Math.hypot(centre.x - x, centre.y - y) <= reach + 2) return found("origin", -1)
        if (takes("axis")) {
            let nearest = -1
            let distance = reach
            for (let axis = 0; axis < 3; ++axis) {
                const along = axisOf(frame, axis)
                const from = scene.mapFrom3DScene(anchor.plus(along.times(length * planeFrom)))
                const to = scene.mapFrom3DScene(anchor.plus(along.times(length * 1.14)))
                const dx = to.x - from.x
                const dy = to.y - from.y
                const span = dx * dx + dy * dy
                // Seen end-on, an arrow is a dot over the origin.
                if (span < 100) continue
                const t = Math.max(0, Math.min(1, ((x - from.x) * dx + (y - from.y) * dy) / span))
                const off = Math.hypot(from.x + t * dx - x, from.y + t * dy - y)
                if (off < distance) {
                    distance = off
                    nearest = axis
                }
            }
            if (nearest >= 0) return found("axis", nearest)
        }
        if (takes("plane")) {
            const near = scene.mapTo3DScene(Qt.vector3d(x, y, 0))
            const ray = scene.mapTo3DScene(Qt.vector3d(x, y, Math.max(1, viewport.sceneDiagonal))).minus(near).normalized()
            let nearest = -1
            let depth = Number.POSITIVE_INFINITY
            for (let axis = 0; axis < 3; ++axis) {
                const normal = axisOf(frame, axis)
                const facing = ray.dotProduct(normal)
                if (Math.abs(facing) < 0.06) continue
                const t = anchor.minus(near).dotProduct(normal) / facing
                const at = near.plus(ray.times(t)).minus(anchor)
                const u = at.dotProduct(axisOf(frame, (axis + 1) % 3)) / length
                const v = at.dotProduct(axisOf(frame, (axis + 2) % 3)) / length
                if (u < planeFrom || v < planeFrom || u > planeTo || v > planeTo || t >= depth) continue
                depth = t
                nearest = axis
            }
            if (nearest >= 0) return found("plane", nearest)
        }
        return null
    }
    function hoverAt(x, y) {
        const next = hitAt(x, y)
        if ((next ? next.kind + next.axis : "") !== (hovered ? hovered.kind + hovered.axis : "")) hovered = next
        pointer = Qt.point(x, y)
        return hovered !== null
    }
    property point pointer: Qt.point(0, 0)
    // What a click does with it, in a word or two, from the tool in use.
    property string purpose: ""

    readonly property var tints: theme ? [theme.axisX, theme.axisY, theme.axisZ] : ["transparent", "transparent", "transparent"]

    View3D {
        id: scene
        objectName: "coordinateSystemView"
        anchors.fill: parent
        renderMode: View3D.Offscreen
        visible: root.shown
        environment: SceneEnvironment {
            backgroundMode: SceneEnvironment.Transparent
            antialiasingMode: SceneEnvironment.MSAA
            antialiasingQuality: SceneEnvironment.High
        }
        camera: root.navigation && root.navigation.projectionMode === "orthographic" ? orthographic : perspective
        Node {
            position: root.navigation ? root.navigation.cameraPosition : Qt.vector3d(0, 0, 0)
            rotation: root.navigation ? root.navigation.orientation : Qt.quaternion(1, 0, 0, 0)
            PerspectiveCamera {
                id: perspective
                clipNear: root.viewport ? root.viewport.perspectiveClipNear : 1
                clipFar: root.viewport ? root.viewport.perspectiveClipFar : 1000
                fieldOfView: root.navigation ? root.navigation.perspectiveFieldOfView : 40
            }
            OrthographicCamera {
                id: orthographic
                z: root.viewport ? root.viewport.orthographicBackoff : 0
                clipNear: root.viewport ? root.viewport.orthographicClipNear : 1
                clipFar: root.viewport ? root.viewport.orthographicClipFar : 1000
                horizontalMagnification: root.navigation ? root.navigation.orthographicMagnification : 1
                verticalMagnification: horizontalMagnification
            }
        }
        DatumTriad {
            objectName: "coordinateSystemTriad"
            position: root.anchor
            xAxis: root.frame.x
            yAxis: root.frame.y
            zAxis: root.frame.z
            length: root.length
            planes: true
            planeFrom: root.planeFrom
            planeTo: root.planeTo
            planeOpacity: root.takes("plane") ? 0.3 : 0.1
            activePlaneOpacity: 0.7
            activePlane: root.hovered ? (root.hovered.kind === "plane" ? root.hovered.axis : -1)
                       : root.pointedPlane >= 0 ? root.pointedPlane : root.activePlane
            activeArrow: root.hovered && root.hovered.kind === "axis" ? root.hovered.axis : -1
            centre: !root.away
            xColor: root.tints[0]
            yColor: root.tints[1]
            zColor: root.tints[2]
            centreColor: root.theme ? (root.hovered && root.hovered.kind === "origin" ? root.theme.accent : root.theme.foreground) : "transparent"
        }
    }

    // X, Y and Z at the arrows' ends, and each plane's name on it.
    Repeater {
        model: root.shown ? 6 : 0
        delegate: Label {
            required property int index
            readonly property int axis: index % 3
            readonly property bool onPlane: index >= 3
            readonly property var at: {
                const revision = root.navigation.revision
                const frame = root.frame
                if (revision < 0 || scene.width <= 0 || scene.height <= 0) return Qt.vector3d(-100, -100, 0)
                const middle = root.length * (root.planeFrom + root.planeTo) / 2
                const offset = onPlane ? root.axisOf(frame, (axis + 1) % 3).plus(root.axisOf(frame, (axis + 2) % 3)).times(middle)
                                       : root.axisOf(frame, axis).times(root.length * 1.14)
                return scene.mapFrom3DScene(root.anchor.plus(offset))
            }
            // Edge-on, a plane has no room for its name.
            readonly property real facing: {
                const back = root.navigation.orientation.times(Qt.vector3d(0, 0, 1))
                return Math.abs(root.axisOf(root.frame, axis).dotProduct(back))
            }
            visible: !onPlane || (root.takes("plane") && facing > 0.3)
            x: at.x - width / 2
            y: at.y - height / 2
            text: onPlane ? root.planeName(axis) : ["X", "Y", "Z"][axis]
            font.bold: true
            font.pixelSize: onPlane && root.theme ? root.theme.fontCaption : 13
            color: onPlane && root.theme ? root.theme.foreground : root.tints[axis]
        }
    }

    Rectangle {
        objectName: "coordinateSystemHint"
        visible: root.hovered !== null && root.shown
        x: Math.min(root.pointer.x + 16, root.width - width - 4)
        y: Math.min(root.pointer.y + 18, root.height - height - 4)
        width: hintText.implicitWidth + 16
        height: hintText.implicitHeight + 8
        radius: root.theme ? root.theme.radius1 : 0
        color: root.theme ? root.theme.surfaceRaised : "transparent"
        border.color: root.theme ? root.theme.border : "transparent"
        Column {
            id: hintText
            anchors.centerIn: parent
            Label {
                text: !root.hovered ? ""
                    : root.hovered.kind === "origin" ? qsTr("%1: origin").arg(root.name)
                    : root.hovered.kind === "axis" ? qsTr("%1: %2 axis").arg(root.name).arg(["X", "Y", "Z"][root.hovered.axis])
                    : qsTr("%1: %2 plane").arg(root.name).arg(root.planeName(root.hovered.axis))
                font.bold: true
                color: root.theme ? root.theme.foreground : "transparent"
            }
            Label {
                visible: text.length > 0
                text: root.purpose
                color: root.theme ? root.theme.muted : "transparent"
                font.pixelSize: root.theme ? root.theme.fontCaption : 11
            }
        }
    }
}
