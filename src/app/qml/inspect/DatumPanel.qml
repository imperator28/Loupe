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

    // How the axes are given, as CAD tools have it: two axes, a plane and an axis in it, or by
    // turning the datum there is. The first of the two is exactly as picked; the second is
    // squared to it, and the third follows by the right-hand rule.
    readonly property int twoAxes: 0
    readonly property int planeAndAxis: 1
    readonly property int turning: 2
    property int method: twoAxes
    readonly property var pairs: method === planeAndAxis
        ? [{ first: "z", second: "x" }, { first: "z", second: "y" }, { first: "x", second: "y" },
           { first: "x", second: "z" }, { first: "y", second: "z" }, { first: "y", second: "x" }]
        : [{ first: "x", second: "y" }, { first: "z", second: "x" }, { first: "y", second: "z" },
           { first: "y", second: "x" }, { first: "x", second: "z" }, { first: "z", second: "y" }]
    property int pairIndex: 0
    readonly property var pair: pairs[pairIndex]
    readonly property string third: "xyz".replace(pair.first, "").replace(pair.second, "")
    // Which steps have been picked: origin, first, second.
    property var picked: [false, false, false]
    function mark(step, done) {
        const next = picked.slice()
        next[step] = done
        picked = next
    }
    function planeName(axis) { return axis === "x" ? "YZ" : axis === "y" ? "ZX" : "XY" }
    function axisTint(axis) {
        return !theme ? "transparent" : axis === "x" ? theme.axisX : axis === "y" ? theme.axisY : theme.axisZ
    }
    function useMethod(index) {
        if (viewport && step >= 0) viewport.cancelPivotPick()
        method = index
        pairIndex = 0
        picked = [picked[0], false, false]
    }
    function usePair(index) {
        if (viewport && step >= 0) viewport.cancelPivotPick()
        pairIndex = index
        picked = [picked[0], false, false]
    }
    // The step whose click the model is waiting for, or -1.
    readonly property int step: picking === "datumOrigin" ? 0
        : picking === "datumPlane" ? 1
        : picking === "datumAxis" ? (viewport.datumPickAxis === pair.first ? 1 : 2) : -1
    function beginStep(index) {
        if (index === 0) viewport.beginDatumPick("datumOrigin")
        else if (index === 1) viewport.beginDatumPick(method === planeAndAxis ? "datumPlane" : "datumAxis", pair.first, "")
        else viewport.beginDatumPick("datumAxis", pair.second, pair.first)
    }
    function toggleStep(index) {
        if (!viewport) return
        if (step === index) viewport.cancelPivotPick()
        else beginStep(index)
    }
    Connections {
        target: root.viewport
        ignoreUnknownSignals: true
        // On to the next step that has not been done, as a CAD tool's dialog does.
        function onDatumPicked(purpose, axis) {
            const done = purpose === "datumOrigin" ? 0 : axis === root.pair.first ? 1 : 2
            root.mark(done, true)
            if (root.method === root.turning) return
            for (let index = done + 1; index < 3; ++index) if (!root.picked[index]) return root.beginStep(index)
        }
    }
    Binding {
        target: root.viewport
        property: "datumHandles"
        value: root.method === root.turning
        when: root.viewport !== null && root.viewport.datumHandles !== undefined
        restoreMode: Binding.RestoreNone
    }
    // The angle the turn buttons take.
    property real turnBy: 90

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
    // One thing to pick: its number, what it is, the button, and the other way round.
    component StepRow: RowLayout {
        id: stepRow
        property int index
        property string label
        property color tint: root.foreground
        property string buttonName
        property string buttonText
        property string hint
        signal reversed()
        property bool reversible: false
        Layout.fillWidth: true
        spacing: 6
        Rectangle {
            Layout.preferredWidth: 18
            Layout.preferredHeight: 18
            radius: 9
            readonly property bool done: root.picked[stepRow.index]
            color: !root.theme ? "transparent" : done || root.step === stepRow.index ? root.theme.accent : root.theme.surfaceSubtle
            border.color: root.theme ? (done || root.step === stepRow.index ? root.theme.accent : root.theme.border) : "transparent"
            Label {
                anchors.centerIn: parent
                visible: !parent.done
                text: stepRow.index + 1
                font.pixelSize: root.theme ? root.theme.fontCaption : 11
                color: root.theme && root.step === stepRow.index ? root.theme.accentForeground : root.subduedForeground
            }
            ToolIcon {
                anchors.centerIn: parent
                visible: parent.done
                width: 12
                height: 12
                name: "check"
                color: root.theme ? root.theme.accentForeground : "transparent"
            }
        }
        Label {
            Layout.preferredWidth: 58
            text: stepRow.label
            font.bold: true
            color: stepRow.tint
        }
        ThemedButton {
            objectName: stepRow.buttonName
            theme: root.theme
            Layout.fillWidth: true
            enabled: root.viewport !== null
            selectedAppearance: root.step === stepRow.index
            text: root.step === stepRow.index ? qsTr("Click on the model…") : stepRow.buttonText
            onClicked: root.toggleStep(stepRow.index)
            ThemedToolTip { theme: root.theme; text: stepRow.hint; visible: parent.hovered && stepRow.hint.length > 0 }
        }
        IconButton {
            objectName: stepRow.buttonName + "Reverse"
            theme: root.theme
            visible: stepRow.reversible
            glyph: "reverse"
            Accessible.name: qsTr("Reverse %1").arg(stepRow.label)
            onClicked: stepRow.reversed()
            ThemedToolTip { theme: root.theme; text: qsTr("Reverse: point it the other way"); visible: parent.hovered }
        }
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
            text: qsTr("The origin and axes of the files you export.")
        }

        // With a part selected: whose axes and origin the model offers to the steps below, and
        // the part's own taken as they are.
        CoordinateSystemPicker {
            Layout.fillWidth: true
            theme: root.theme
            viewport: root.viewport
            visible: system !== null && system.sources.length > 1
            planes: false
            named: false
        }
        ThemedButton {
            objectName: "datumMatch"
            theme: root.theme
            Layout.fillWidth: true
            visible: root.viewport !== null && root.viewport.coordinateSystem !== undefined
                     && root.viewport.coordinateSystem.source === "part"
            text: visible ? qsTr("Use %1's origin and axes").arg(root.viewport.coordinateSystem.name) : ""
            onClicked: {
                root.viewport.matchDatumToSystem()
                root.picked = [true, true, true]
            }
        }

        SectionTitle { text: qsTr("Origin (%1)").arg(root.unit) }
        StepRow {
            index: 0
            label: qsTr("Origin")
            buttonName: "datumPickOrigin"
            buttonText: qsTr("Pick point")
            hint: qsTr("A corner, an edge's middle, a hole's centre or a point on a face")
        }
        AxisFields {
            fieldName: "datumOriginField"
            suffix: qsTr("Origin")
            values: root.taskController ? root.taskController.datumOrigin : Qt.vector3d(0, 0, 0)
            write: function(value) { return root.lengthText(value) }
            onTyped: function(axis, text) { root.typeOrigin(axis, text) }
        }

        SectionTitle { text: qsTr("Axes") }
        ThemedSegmentedControl {
            objectName: "datumMethodSwitch"
            theme: root.theme
            Layout.fillWidth: true
            model: [qsTr("Two axes"), qsTr("Plane + axis"), qsTr("Rotate")]
            currentIndex: root.method
            Accessible.name: qsTr("How to define the axes")
            onActivated: function(index) { root.useMethod(index) }
        }
        ThemedComboBox {
            objectName: "datumPairBox"
            theme: root.theme
            Layout.fillWidth: true
            visible: root.method !== root.turning
            model: root.pairs.map(function(pair) {
                const second = pair.second.toUpperCase()
                return root.method === root.planeAndAxis ? qsTr("%1 plane, then %2 axis").arg(root.planeName(pair.first)).arg(second)
                                                         : qsTr("%1 axis, then %2 axis").arg(pair.first.toUpperCase()).arg(second)
            })
            currentIndex: root.pairIndex
            Accessible.name: qsTr("Which axes to pick")
            onActivated: function(index) { root.usePair(index) }
        }
        StepRow {
            visible: root.method !== root.turning
            index: 1
            label: root.method === root.planeAndAxis ? qsTr("%1 plane").arg(root.planeName(root.pair.first))
                                                     : qsTr("%1 axis").arg(root.pair.first.toUpperCase())
            tint: root.axisTint(root.pair.first)
            buttonName: "datumPickFirst"
            buttonText: root.method === root.planeAndAxis ? qsTr("Pick face") : qsTr("Pick line")
            hint: root.method === root.planeAndAxis ? qsTr("A flat face: %1 points out of it").arg(root.pair.first.toUpperCase())
                                                    : qsTr("A straight edge, a round face's axis, or a flat face for its normal")
            reversible: true
            // About the second axis, so that one stays.
            onReversed: root.taskController.turnDatum(root.pair.second, 180)
        }
        StepRow {
            visible: root.method !== root.turning
            index: 2
            label: qsTr("%1 axis").arg(root.pair.second.toUpperCase())
            tint: root.axisTint(root.pair.second)
            buttonName: "datumPickSecond"
            buttonText: qsTr("Pick line")
            hint: qsTr("A straight edge, a round face's axis, or a flat face for its normal. Squared to %1.").arg(root.pair.first.toUpperCase())
            reversible: true
            onReversed: root.taskController.turnDatum(root.pair.first, 180)
        }
        Hint {
            visible: root.method !== root.turning
            text: qsTr("%1 follows from the other two (right-hand rule).").arg(root.third.toUpperCase())
        }

        Hint {
            visible: root.method === root.turning
            text: qsTr("Drag a ring on the model to turn the datum, or an arrow to move it. Hold Shift for in-between values. Or turn it here:")
        }
        RowLayout {
            visible: root.method === root.turning
            Layout.fillWidth: true
            spacing: 6
            Label { text: qsTr("Turn by"); color: root.foreground }
            ThemedTextField {
                objectName: "datumTurnBy"
                theme: root.theme
                Layout.fillWidth: true
                text: root.formatted(root.turnBy, 3)
                selectByMouse: true
                inputMethodHints: Qt.ImhFormattedNumbersOnly
                Accessible.name: qsTr("Turn by, in degrees")
                onEditingFinished: {
                    const value = Number(text)
                    if (text.length > 0 && Number.isFinite(value) && value !== 0) root.turnBy = Math.abs(value)
                    text = Qt.binding(function() { return root.formatted(root.turnBy, 3) })
                }
            }
            Label { text: "°"; color: root.foreground }
        }
        Repeater {
            model: ["x", "y", "z"]
            delegate: RowLayout {
                id: turnRow
                required property string modelData
                visible: root.method === root.turning
                Layout.fillWidth: true
                spacing: 6
                Label {
                    Layout.preferredWidth: 64
                    text: qsTr("About %1").arg(turnRow.modelData.toUpperCase())
                    font.bold: true
                    color: root.axisTint(turnRow.modelData)
                }
                Repeater {
                    model: [-1, 1]
                    delegate: ThemedButton {
                        required property int modelData
                        objectName: "datumTurn-" + turnRow.modelData + (modelData < 0 ? "-minus" : "-plus")
                        theme: root.theme
                        Layout.fillWidth: true
                        text: (modelData < 0 ? "−" : "+") + root.formatted(root.turnBy, 3) + "°"
                        onClicked: root.taskController.turnDatum(turnRow.modelData, modelData * root.turnBy)
                    }
                }
            }
        }
        Hint {
            visible: root.method === root.turning
            text: qsTr("Turned from the file's axes, about X, then Y, then Z:")
        }
        AxisFields {
            visible: root.method === root.turning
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
        RowLayout {
            Layout.fillWidth: true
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
            ThemedButton {
                objectName: "datumClear"
                theme: root.theme
                enabled: root.datumSet
                text: qsTr("Clear")
                Accessible.name: qsTr("Clear datum")
                onClicked: {
                    root.taskController.clearDatum()
                    root.picked = [false, false, false]
                }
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
    }
}
