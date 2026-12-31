import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Where an exported file has its origin and which way its axes point (#46). Picked on the
// model or typed; the model on screen stays where it is, and the triad shows the new axes.
Rectangle {
    id: root
    // The AssemblyEditor.
    property QtObject taskController
    property QtObject documentController
    property Item viewport: null
    property QtObject theme
    readonly property color foreground: theme ? theme.foreground : "transparent"
    readonly property color subduedForeground: theme ? theme.muted : "transparent"
    signal closeRequested()

    readonly property string unit: documentController ? documentController.effectiveUnit : "mm"
    readonly property real unitMm: unit === "in" ? 25.4 : 1
    readonly property bool datumSet: taskController !== null && taskController.datumSet
    readonly property string picking: viewport && viewport.pickingPivot ? viewport.pivotPickPurpose : ""

    function component3(vector, axis) { return axis === 0 ? vector.x : axis === 1 ? vector.y : vector.z }
    function formatted(value, digits) {
        const factor = Math.pow(10, digits)
        const rounded = Math.round(value * factor) / factor
        // No "-0".
        return Number.isFinite(rounded) ? String(rounded === 0 ? 0 : rounded) : "0"
    }
    function lengthText(mm) { return formatted(mm / unitMm, unit === "in" ? 4 : 3) }

    function typeOrigin(axis, text) {
        const value = Number(text)
        if (!taskController || text.length === 0 || !Number.isFinite(value)) return
        if (text === lengthText(component3(taskController.datumOrigin, axis))) return
        const at = taskController.datumOrigin
        const mm = value * unitMm
        taskController.setDatumOrigin(axis === 0 ? mm : at.x, axis === 1 ? mm : at.y, axis === 2 ? mm : at.z)
    }
    function typeAngle(axis, text) {
        const value = Number(text)
        if (!taskController || text.length === 0 || !Number.isFinite(value)) return
        const angles = taskController.datumAngles
        if (text === formatted(component3(angles, axis), 3)) return
        taskController.setDatumAngles(axis === 0 ? value : angles.x, axis === 1 ? value : angles.y, axis === 2 ? value : angles.z)
    }
    function togglePick(purpose) {
        if (!viewport) return
        if (picking === purpose) viewport.cancelPivotPick()
        else viewport.beginDatumPick(purpose)
    }

    implicitWidth: 340
    implicitHeight: content.implicitHeight + 32
    height: implicitHeight
    radius: root.theme ? root.theme.radius4 : 0
    property bool embedded: false
    color: embedded || !root.theme ? "transparent" : root.theme.surfaceRaised
    border.color: embedded || !root.theme ? "transparent" : root.theme.border

    component SectionTitle: Label {
        Layout.fillWidth: true
        Layout.topMargin: 4
        font.bold: true
        color: root.foreground
    }
    component Hint: Label {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        color: root.subduedForeground
        font.pixelSize: root.theme ? root.theme.fontCaption : 11
    }
    component PickButton: ThemedButton {
        property string purpose
        theme: root.theme
        Layout.fillWidth: true
        enabled: root.viewport !== null
        selectedAppearance: root.picking === purpose
        onClicked: root.togglePick(purpose)
    }
    // Three fields, X, Y and Z, showing `values` until typed into.
    component AxisFields: RowLayout {
        id: fields
        property var values: Qt.vector3d(0, 0, 0)
        property string fieldName
        property string suffix
        property var write: function(value) { return String(value) }
        signal typed(int axis, string text)
        Layout.fillWidth: true
        spacing: root.theme ? root.theme.spacing2 : 8
        Repeater {
            model: 3
            delegate: RowLayout {
                id: axisCell
                required property int index
                readonly property string shown: fields.write(root.component3(fields.values, index))
                Layout.fillWidth: true
                spacing: 4
                Label {
                    text: ["X", "Y", "Z"][axisCell.index]
                    font.bold: true
                    color: root.theme ? [root.theme.axisX, root.theme.axisY, root.theme.axisZ][axisCell.index] : "transparent"
                }
                ThemedTextField {
                    objectName: fields.fieldName + axisCell.index
                    theme: root.theme
                    Layout.fillWidth: true
                    Layout.preferredWidth: 60
                    text: axisCell.shown
                    selectByMouse: true
                    inputMethodHints: Qt.ImhFormattedNumbersOnly
                    Accessible.name: qsTr("%1 %2").arg(fields.suffix).arg(["X", "Y", "Z"][axisCell.index])
                    onEditingFinished: {
                        fields.typed(axisCell.index, text)
                        // Typing broke the binding; show what it came to.
                        text = Qt.binding(function() { return axisCell.shown })
                    }
                }
            }
        }
    }

    ColumnLayout {
        id: content
        anchors.fill: parent
        anchors.margins: 16
        spacing: 10

        RowLayout {
            Layout.fillWidth: true
            visible: !root.embedded
            Label { text: qsTr("Datum"); font.bold: true; Layout.fillWidth: true; color: root.foreground }
            IconButton { theme: root.theme; glyph: "close"; Accessible.name: qsTr("Close datum"); onClicked: root.closeRequested() }
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: root.subduedForeground
            text: qsTr("Sets the origin and axes of the files you export. The file you opened is not changed.")
        }

        SectionTitle { text: qsTr("Origin (%1)").arg(root.unit) }
        PickButton { objectName: "datumPickOrigin"; purpose: "datumOrigin"; text: qsTr("Pick origin") }
        AxisFields {
            fieldName: "datumOriginField"
            suffix: qsTr("Origin")
            values: root.taskController ? root.taskController.datumOrigin : Qt.vector3d(0, 0, 0)
            write: function(value) { return root.lengthText(value) }
            onTyped: function(axis, text) { root.typeOrigin(axis, text) }
        }

        SectionTitle { text: qsTr("Orientation") }
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            PickButton {
                objectName: "datumPickZ"
                purpose: "datumZ"
                text: qsTr("Z from a face")
                ThemedToolTip { theme: root.theme; text: qsTr("Z points out of the face, or along the edge or axis, you click"); visible: parent.hovered }
            }
            PickButton {
                objectName: "datumPickX"
                purpose: "datumX"
                text: qsTr("X from an edge")
                ThemedToolTip { theme: root.theme; text: qsTr("X follows the edge, axis or face you click, square to Z"); visible: parent.hovered }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            ThemedButton {
                objectName: "datumYUp"
                theme: root.theme
                Layout.fillWidth: true
                text: qsTr("Y up → Z up")
                onClicked: root.taskController.turnDatum("x", -90)
            }
            ThemedButton {
                theme: root.theme
                Layout.fillWidth: true
                text: qsTr("Flip Z")
                onClicked: root.taskController.turnDatum("x", 180)
            }
            ThemedButton {
                theme: root.theme
                Layout.fillWidth: true
                text: qsTr("Turn 90°")
                onClicked: root.taskController.turnDatum("z", 90)
                ThemedToolTip { theme: root.theme; text: qsTr("Turn X and Y a quarter turn about Z"); visible: parent.hovered }
            }
        }
        Hint { text: qsTr("Or type how the axes turn, in degrees about X, then Y, then Z:") }
        AxisFields {
            fieldName: "datumAngleField"
            suffix: qsTr("Turn about")
            values: root.taskController ? root.taskController.datumAngles : Qt.vector3d(0, 0, 0)
            write: function(value) { return root.formatted(value, 3) }
            onTyped: function(axis, text) { root.typeAngle(axis, text) }
        }

        SectionTitle { text: qsTr("On export") }
        ThemedSegmentedControl {
            objectName: "datumModeSwitch"
            theme: root.theme
            Layout.fillWidth: true
            enabled: root.datumSet
            model: [qsTr("Move the model"), qsTr("Add axes only")]
            currentIndex: root.taskController && root.taskController.datumMode === "axes" ? 1 : 0
            Accessible.name: qsTr("What the datum does on export")
            onActivated: function(index) { root.taskController.datumMode = index === 1 ? "axes" : "move" }
        }
        Label {
            objectName: "datumSummary"
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: root.foreground
            text: {
                if (!root.datumSet) return qsTr("No datum: files keep the origin they came with.")
                if (root.taskController.datumMode === "axes")
                    return qsTr("Geometry stays where it is; STEP files get a named set of axes here.")
                const shift = root.taskController.datumShift
                const turn = root.taskController.modelAngles
                const parts = []
                for (let axis = 0; axis < 3; ++axis) parts.push(root.lengthText(root.component3(shift, axis)))
                const moves = qsTr("Model moves by X %1, Y %2, Z %3 %4").arg(parts[0]).arg(parts[1]).arg(parts[2]).arg(root.unit)
                return turn.length() < 1e-4 ? moves
                    : qsTr("%1, after turning %2° about X, %3° about Y, %4° about Z").arg(moves).arg(root.formatted(turn.x, 2))
                          .arg(root.formatted(turn.y, 2)).arg(root.formatted(turn.z, 2))
            }
        }
        ThemedSwitch {
            objectName: "datumReadSwitch"
            theme: root.theme
            Layout.fillWidth: true
            enabled: root.datumSet
            text: qsTr("Measure from the datum")
            checked: root.taskController !== null && root.taskController.readInDatum
            onToggled: {
                root.taskController.readInDatum = checked
                checked = Qt.binding(function() { return root.taskController !== null && root.taskController.readInDatum })
            }
        }
        Hint { text: qsTr("Used by STEP and STL files. Drawings, and parts exported in Local coordinates, keep their own origin.") }
        Label {
            Layout.fillWidth: true
            visible: text.length > 0
            wrapMode: Text.WordWrap
            color: root.theme ? root.theme.warning : "transparent"
            text: root.taskController ? root.taskController.message : ""
        }
        ThemedButton {
            objectName: "datumClear"
            theme: root.theme
            Layout.fillWidth: true
            enabled: root.datumSet
            text: qsTr("Clear datum")
            onClicked: root.taskController.clearDatum()
        }
    }
}
