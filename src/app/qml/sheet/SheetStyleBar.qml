import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../inspect"

// How the selection looks, or what the tool in hand adds next. Only what applies to it is here,
// and what is rarely changed is under More; the tools themselves are in the dock below.
Rectangle {
    id: root

    required property QtObject theme
    property QtObject edit: null
    // The room there is. What does not fit is under More.
    property real available: 600
    readonly property var look: edit ? edit.look : ({})
    // Every tool is as wide as the longest name needs.
    readonly property int cell: 2 * Math.ceil(([qsTr("Border"), qsTr("Curved"), qsTr("Color"), qsTr("Italic")].reduce((most, name) => Math.max(most, names.advanceWidth(name)), 0) + 10) / 2)
    FontMetrics { id: names; font.pixelSize: root.theme.fontCaption }
    readonly property bool sized: (look.width ?? 0) > 0 || (look.diameter ?? 0) > 0 || (look.length ?? 0) > 0
    readonly property bool wanted: look.color !== undefined
    readonly property bool compact: available < 690
    // The keyboard goes back to the drawing, or the text being typed.
    signal finished()

    width: row.implicitWidth + 2 * 5
    height: row.implicitHeight + 2 * 5
    radius: 9
    color: Qt.alpha(theme.viewportToolbarFill, 1) // no lines of the drawing through it
    border.color: theme.viewportToolbarHairline
    visible: wanted

    // What is between its buttons is not the drawing under it.
    TapHandler { gesturePolicy: TapHandler.ReleaseWithinBounds }
    HoverHandler { cursorShape: Qt.ArrowCursor }

    function set(key, value) { edit.set(key, value) }
    function shown(name) { return name === "ink" ? theme.foreground : name }

    ThemedColorDialog {
        id: customColor
        property string key
        theme: root.theme
        title: qsTr("Custom color")
        function ask(key) {
            const now = root.look[key]
            this.key = key
            selectedColor = now === "none" ? root.edit.fills[1] : root.shown(now)
            open()
        }
        onAccepted: root.set(key, pickedColor.toString())
        onClosed: root.finished()
    }

    RowLayout {
        id: row
        anchors.centerIn: parent
        spacing: 1

        Field {
            id: fontSection
            visible: root.look.hasWords === true && !root.compact
            name: qsTr("Font")
            implicitWidth: 124
            FontBox { width: parent.width }
        }
        // How large a shape is: exact, to compare it with what is under it.
        LengthField { key: "width"; name: qsTr("Width") }
        LengthField { key: "height"; name: qsTr("Height"); Layout.leftMargin: 4 }
        LengthField { key: "diameter"; name: qsTr("Diameter") }
        LengthField { key: "length"; name: qsTr("Length") }
        Gap { visible: root.sized }

        // Smaller, the size and larger are one control.
        Field {
            visible: root.look.hasWords === true
            Layout.leftMargin: fontSection.visible ? 5 : 0
            name: qsTr("Size")
            implicitWidth: 104
            Rectangle {
                anchors.fill: parent
                radius: root.theme.radius2
                color: root.theme.control
                border.color: root.theme.border
            }
            Row {
                StepButton {
                    objectName: "styleSmaller"
                    glyph: "styleSmaller"
                    hint: qsTr("Smaller text (Ctrl+Shift+,)")
                    onClicked: root.edit.stepSize(-1)
                }
                SizeField {}
                StepButton {
                    objectName: "styleLarger"
                    glyph: "styleLarger"
                    hint: qsTr("Larger text (Ctrl+Shift+.)")
                    onClicked: root.edit.stepSize(1)
                }
            }
        }
        FaceButtons {
            visible: root.look.hasWords === true && !root.compact
            Layout.leftMargin: 4
        }
        Gap { visible: root.look.hasWords === true }

        PaneButton {
            objectName: "styleColor"
            text: root.look.hasLine === true ? qsTr("Line") : qsTr("Color")
            hint: root.look.hasLine === true ? qsTr("Color, thickness and dashes") : qsTr("Color of the text")
            visible: root.look.hasColor === true
            swatch: root.look.hasLine === true ? "line" : "text"
            value: root.look.color ?? "ink"
            pane: ColorPane { key: "color"; colors: root.edit ? root.edit.colors : []; lines: root.look.hasLine === true }
        }
        PaneButton {
            objectName: "styleFill"
            text: qsTr("Fill")
            hint: qsTr("What is behind it")
            visible: root.look.hasFill === true
            swatch: "fill"
            value: root.look.fill ?? "none"
            pane: ColorPane { key: "fill"; colors: root.edit ? root.edit.fills : []; none: true; fades: root.look.fill !== "none" }
        }
        PaneButton {
            objectName: "styleStroke"
            text: qsTr("Border")
            hint: qsTr("Color, thickness and dashes of its outline")
            visible: root.look.hasStroke === true
            swatch: "stroke"
            value: root.look.stroke ?? "none"
            pane: ColorPane { key: "stroke"; colors: root.edit ? root.edit.colors : []; none: true; lines: root.look.stroke !== "none" }
        }
        PaneButton {
            objectName: "styleStart"
            text: qsTr("Start")
            hint: qsTr("What is at its first point")
            visible: root.look.hasCurve === true
            symbol: EndMark { end: root.look.start ?? "none" }
            pane: EndPane { key: "start" }
        }
        PaneButton {
            objectName: "styleFinish"
            text: qsTr("End")
            hint: qsTr("What is at its last point")
            visible: root.look.hasCurve === true
            symbol: EndMark { end: root.look.finish ?? "none"; last: true }
            pane: EndPane { key: "finish" }
        }
        BarButton {
            objectName: "styleCurved"
            visible: root.look.hasCurve === true
            glyph: "styleCurve"
            text: qsTr("Curved")
            hint: qsTr("Bends smoothly through its points")
            lit: root.look.curved === true
            onClicked: root.set("curved", !root.look.curved)
        }
        Gap {}
        PaneButton {
            objectName: "styleMore"
            text: qsTr("More")
            glyph: "styleMore"
            hint: ""
            pane: MorePane {}
        }
    }

    // Something to set that is wider than a tool, with its name on the same line as theirs.
    component Field: Item {
        property string name
        default property alias content: box.data
        implicitHeight: 44
        Item { id: box; y: 2; width: parent.width; height: 24 }
        Label {
            y: 27
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: parent.name
            color: root.theme.muted
            font.pixelSize: root.theme.fontCaption
        }
    }
    component Gap: Rectangle {
        Layout.leftMargin: 5
        Layout.rightMargin: 5
        implicitWidth: 1
        implicitHeight: 28
        color: root.theme.border
    }

    component StepButton: ThemedToolButton {
        id: step
        property string glyph
        property string hint
        theme: root.theme
        // The text being typed keeps the keyboard.
        focusPolicy: Qt.TabFocus
        width: 30
        height: 24
        padding: 0
        leftPadding: 0
        rightPadding: 0
        topPadding: 0
        bottomPadding: 0
        Accessible.name: hint
        contentItem: Item {
            ToolIcon { x: 6; y: 3; width: 18; height: 18; strokeWidth: 1.25; name: step.glyph; color: root.theme.foreground }
        }
        ThemedToolTip { theme: root.theme; text: step.hint; visible: step.hovered }
    }
    component FaceButtons: RowLayout {
        spacing: 1
        BarButton {
            objectName: "styleBold"
            glyph: "styleBold"
            text: qsTr("Bold")
            hint: qsTr("Bold (Ctrl+B)")
            lit: root.look.bold === true
            onClicked: root.set("bold", !root.look.bold)
        }
        BarButton {
            objectName: "styleItalic"
            glyph: "styleItalic"
            text: qsTr("Italic")
            hint: qsTr("Italic (Ctrl+I)")
            lit: root.look.italic === true
            onClicked: root.set("italic", !root.look.italic)
        }
    }

    component SizeField: ThemedTextField {
        id: size
        objectName: "styleSize"
        readonly property string current: root.look.size === undefined ? "" : String(Number(root.look.size.toPrecision(3))).replace(/^0\./, ".")
        theme: root.theme
        width: 44
        height: 24
        leftPadding: 2
        rightPadding: 2
        topPadding: 0
        bottomPadding: 0
        // The control around it has the frame.
        background: Rectangle { radius: root.theme.radius1; color: size.activeFocus ? root.theme.surface3 : "transparent"; border.width: size.activeFocus ? 1 : 0; border.color: root.theme.accent }
        horizontalAlignment: TextInput.AlignHCenter
        font.features: { "tnum": 1 }
        selectByMouse: true
        inputMethodHints: Qt.ImhFormattedNumbersOnly
        Accessible.name: qsTr("Text height")
        text: current
        onActiveFocusChanged: if (activeFocus) selectAll(); else text = Qt.binding(() => size.current)
        onAccepted: {
            const number = Number(text.replace(",", "."))
            if (number > 0) root.set("size", number)
            root.finished()
        }
        Keys.onEscapePressed: root.finished()
        ThemedToolTip { theme: root.theme; text: qsTr("Height of the capitals, in drawing units"); visible: size.hovered && !size.activeFocus }
    }

    component LengthField: Field {
        id: lengthField
        property string key
        readonly property real now: root.look[key] ?? 0
        readonly property string unit: root.look.unit ?? ""
        // Read again when the unit is another.
        readonly property string current: now > 0 && unit.length > 0 ? root.edit.sizeText(now) : ""
        readonly property string exact: now > 0 && unit.length > 0 ? root.edit.sizeText(now, true) : ""
        function use() {
            if (!input.edited) return
            input.edited = false
            root.edit.setSize(key, input.text)
        }
        visible: now > 0
        // As wide as its number needs, in steps: it does not twitch while a shape is dragged.
        implicitWidth: Math.max(84, Math.ceil((digits.advanceWidth + input.leftPadding + input.rightPadding + 6) / 12) * 12)
        TextMetrics { id: digits; font: input.font; text: input.text.replace(/[0-9]/g, "0") }
        ThemedTextField {
            id: input
            objectName: "style-" + lengthField.key
            property bool edited: false
            theme: root.theme
            width: parent.width
            height: 24
            leftPadding: 7
            rightPadding: unitButton.width + 4
            topPadding: 0
            bottomPadding: 0
            horizontalAlignment: TextInput.AlignRight
            font.features: { "tnum": 1 }
            selectByMouse: true
            Accessible.name: lengthField.name
            Accessible.description: lengthField.exact + " " + lengthField.unit
            text: lengthField.current
            onTextEdited: edited = true
            onActiveFocusChanged: {
                if (activeFocus) { selectAll(); return }
                lengthField.use()
                text = Qt.binding(() => lengthField.current)
            }
            onAccepted: { lengthField.use(); root.finished() }
            Keys.onEscapePressed: { edited = false; root.finished() }
            ThemedToolTip {
                theme: root.theme
                text: lengthField.exact + " " + lengthField.unit
                visible: input.hovered && !unitButton.hovered && !input.activeFocus && lengthField.exact !== lengthField.current
            }
            AbstractButton {
                id: unitButton
                objectName: "style-" + lengthField.key + "-unit"
                anchors.right: parent.right
                anchors.rightMargin: 2
                anchors.verticalCenter: parent.verticalCenter
                width: unitLabel.implicitWidth + 9
                height: 20
                hoverEnabled: true
                focusPolicy: Qt.NoFocus
                Accessible.name: qsTr("Unit sizes are shown in: %1").arg(lengthField.unit)
                background: Rectangle { radius: root.theme.radius1; color: unitButton.hovered || units.visible ? root.theme.surface3 : "transparent" }
                contentItem: Label {
                    id: unitLabel
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    text: lengthField.unit
                    color: unitButton.hovered || units.visible ? root.theme.foreground : root.theme.muted
                    font.pixelSize: root.theme.fontCaption
                }
                onClicked: {
                    // What was typed was meant in the unit it was typed in.
                    lengthField.use()
                    units.popup(unitButton, 0, unitButton.height + 4)
                }
                ThemedToolTip { theme: root.theme; text: qsTr("Show sizes in mm, in or pt"); visible: unitButton.hovered && !units.visible }
                ThemedMenu {
                    id: units
                    theme: root.theme
                    implicitWidth: 100
                    readonly property string own: root.look.unit !== undefined && root.edit.sizeUnits.length > 3 ? root.edit.sizeUnits[0] : ""
                    onClosed: root.finished()
                    // The drawing's own first, where it is none of the others.
                    UnitChoice { name: units.own }
                    UnitChoice { name: "mm" }
                    UnitChoice { name: "in" }
                    UnitChoice { name: "pt" }
                }
            }
        }
    }

    component UnitChoice: ThemedMenuItem {
        property string name
        objectName: "sizesIn-" + name
        theme: root.theme
        implicitWidth: 92
        visible: name.length > 0
        text: name
        checkable: true
        checked: root.look.unit === name
        onTriggered: {
            root.edit.sizeUnit = name
            checked = Qt.binding(() => root.look.unit === name)
        }
    }

    component FontBox: ThemedComboBox {
        id: fonts
        objectName: "styleFont"
        readonly property string current: root.look.font ?? ""
        theme: root.theme
        implicitHeight: 24
        focusPolicy: Qt.NoFocus
        model: [qsTr("Standard")].concat(root.edit ? root.edit.fonts : [])
        Accessible.name: qsTr("Font")
        currentIndex: Math.max(0, model.indexOf(current))
        displayText: current.length > 0 ? current : model[0]
        onActivated: function(index) {
            root.set("font", index === 0 ? "" : model[index])
            currentIndex = Qt.binding(() => Math.max(0, model.indexOf(current)))
            root.finished()
        }
        popup.width: 210
        popup.onClosed: root.finished()
    }

    component BarButton: BarTool {
        theme: root.theme
        cell: root.cell
    }
    // The colour something has now, drawn as what it colours.
    component Swatch: Item {
        id: swatch
        property string kind
        property string value
        readonly property color shade: value === "none" || value === "" ? root.theme.muted : root.shown(value)
        anchors.fill: parent
        Rectangle {
            visible: swatch.kind === "fill" || swatch.kind === "stroke"
            anchors.fill: parent
            anchors.margins: 1
            radius: 4
            color: swatch.kind === "fill" && swatch.value !== "none" ? swatch.shade : "transparent"
            border.width: swatch.kind === "stroke" && swatch.value !== "none" ? 2.5 : 1.25
            border.color: swatch.kind === "stroke" || swatch.value === "none" ? swatch.shade : root.theme.borderPanel
        }
        // None.
        Rectangle {
            visible: swatch.value === "none"
            anchors.centerIn: parent
            width: 17
            height: 1.25
            rotation: -45
            antialiasing: true
            color: root.theme.muted
        }
        Rectangle {
            visible: swatch.kind === "line"
            anchors.centerIn: parent
            width: 20
            height: 3
            radius: 1.5
            rotation: -45
            antialiasing: true
            color: swatch.shade
        }
        ToolIcon { visible: swatch.kind === "text"; x: 2; y: -1; width: 14; height: 14; strokeWidth: 1.25; name: "styleLetter"; color: root.theme.muted }
        Rectangle { visible: swatch.kind === "text"; x: 1; y: 14; width: 16; height: 3; radius: 1; color: swatch.shade }
    }
    // An end of a line, and a piece of the line.
    component EndMark: ToolIcon {
        property string end
        property bool last: false
        width: 18
        height: 18
        strokeWidth: 1.25
        name: "end-" + end
        color: root.theme.foreground
        transform: Scale { origin.x: 9; xScale: last ? -1 : 1 }
    }
    component EndPane: GridLayout {
        id: ends
        property string key
        columns: 4
        columnSpacing: 2
        rowSpacing: 2
        Repeater {
            model: [{ end: "none", name: qsTr("None") }, { end: "arrow", name: qsTr("Arrow") }, { end: "open", name: qsTr("Open arrow") }, { end: "bar", name: qsTr("Bar") },
                    { end: "dot", name: qsTr("Dot") }, { end: "ring", name: qsTr("Circle") }, { end: "square", name: qsTr("Square") }, { end: "diamond", name: qsTr("Diamond") }]
            delegate: ThemedToolButton {
                id: choice
                required property var modelData
                objectName: "styleEnd-" + modelData.end
                theme: root.theme
                focusPolicy: Qt.TabFocus
                implicitWidth: 40
                implicitHeight: 32
                checked: root.look[ends.key] === modelData.end
                checkedFill: root.theme.viewportToolbarActive
                Accessible.name: modelData.name
                onClicked: root.set(ends.key, modelData.end)
                contentItem: Item { EndMark { anchors.centerIn: parent; end: choice.modelData.end; last: ends.key === "finish" } }
                ThemedToolTip { theme: root.theme; text: choice.modelData.name; visible: choice.hovered }
            }
        }
    }

    component PaneButton: BarButton {
        id: opener
        property alias pane: paneLoader.sourceComponent
        property string swatch
        property string value
        Swatch { parent: opener.symbolPlace; visible: opener.swatch.length > 0; kind: opener.swatch; value: opener.value }
        lit: popup.visible
        onClicked: popup.visible ? popup.close() : popup.open()
        onVisibleChanged: if (!visible) popup.close()
        Popup {
            id: popup
            objectName: opener.objectName + "Pane"
            y: opener.height + 9
            x: Math.round((opener.width - width) / 2)
            margins: 8
            padding: root.theme.spacing3
            // On the button it closes by the button.
            closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
            contentItem: Loader { id: paneLoader; active: popup.visible }
            background: ElevatedPanel { theme: root.theme; flat: true; cornerRadius: root.theme.radius4 }
            enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: root.theme.durFast } }
        }
    }

    component ColorPane: ColumnLayout {
        id: pane
        property string key
        property var colors: []
        property bool none: false
        property bool lines: false
        property bool fades: false
        readonly property string now: root.look[key] ?? "ink"
        readonly property bool custom: now !== "none" && colors.indexOf(now) < 0
        spacing: root.theme.spacing3
        GridLayout {
            columns: pane.colors.length > 8 ? 8 : pane.colors.length + 1 + (pane.none ? 1 : 0)
            columnSpacing: 2
            rowSpacing: 2
            Repeater {
                model: (pane.none ? ["none"] : []).concat(pane.colors).concat(["custom"])
                delegate: ThemedToolButton {
                    id: choice
                    required property string modelData
                    readonly property bool isCustom: modelData === "custom"
                    objectName: "styleChoice-" + modelData
                    theme: root.theme
                    focusPolicy: Qt.TabFocus
                    implicitWidth: 28
                    implicitHeight: 28
                    checked: isCustom ? pane.custom : pane.now === modelData
                    checkedFill: root.theme.viewportToolbarActive
                    Accessible.name: isCustom ? qsTr("Custom color") : modelData === "none" ? qsTr("None") : modelData === "ink" ? qsTr("Ink") : modelData
                    onClicked: isCustom ? customColor.ask(pane.key) : root.set(pane.key, modelData)
                    contentItem: Item {
                        Rectangle {
                            anchors.centerIn: parent
                            width: 18
                            height: 18
                            radius: 9
                            color: choice.modelData === "none" ? "transparent" : choice.isCustom ? (pane.custom ? root.shown(pane.now) : "transparent") : root.shown(choice.modelData)
                            border.width: 1
                            border.color: choice.checked ? root.theme.accent : root.theme.borderPanel
                        }
                        Rectangle {
                            visible: choice.modelData === "none"
                            anchors.centerIn: parent
                            width: 16
                            height: 1.5
                            rotation: -45
                            antialiasing: true
                            color: root.theme.muted
                        }
                        ToolIcon {
                            visible: choice.isCustom && !pane.custom
                            anchors.centerIn: parent
                            width: 14
                            height: 14
                            name: "add"
                            color: root.theme.foreground
                        }
                    }
                    ThemedToolTip {
                        theme: root.theme
                        text: choice.isCustom ? qsTr("Custom color") : choice.modelData === "none" ? qsTr("None") : qsTr("Like the drawing's own lines")
                        visible: choice.hovered && (choice.isCustom || choice.modelData === "none" || choice.modelData === "ink")
                    }
                }
            }
        }
        RowLayout {
            visible: pane.lines
            spacing: 2
            Repeater {
                model: [0.18, 0.25, 0.35, 0.5, 0.7, 1.0, 1.4]
                delegate: ThemedToolButton {
                    id: weight
                    required property real modelData
                    objectName: "styleWeight-" + modelData
                    theme: root.theme
                    focusPolicy: Qt.TabFocus
                    implicitWidth: 30
                    implicitHeight: 28
                    checked: Math.abs((root.look.weight ?? 0) - modelData) < 0.005
                    checkedFill: root.theme.viewportToolbarActive
                    Accessible.name: qsTr("%1 mm").arg(modelData)
                    onClicked: root.set("weight", modelData)
                    contentItem: Item {
                        Rectangle { anchors.centerIn: parent; width: 18; height: Math.max(1, weight.modelData * 4); radius: height / 2; color: root.theme.foreground }
                    }
                    ThemedToolTip { theme: root.theme; text: weight.Accessible.name; visible: weight.hovered }
                }
            }
        }
        ThemedSegmentedControl {
            objectName: "styleDashed"
            visible: pane.lines
            theme: root.theme
            Layout.fillWidth: true
            activeFocusOnTab: false
            model: [qsTr("Solid"), qsTr("Dashed")]
            currentIndex: root.look.dashed === true ? 1 : 0
            onActivated: function(index) { root.set("dashed", index === 1) }
        }
        PaneSlider {
            objectName: "styleOpacity"
            visible: pane.fades
            label: qsTr("Opacity")
            from: 0.1
            to: 1
            value: root.look.fillOpacity ?? 1
            shownAs: qsTr("%1%").arg(Math.round(value * 100))
            onPicked: function(to) { root.set("fillOpacity", to) }
        }
    }

    component PaneSlider: RowLayout {
        id: sliding
        property string label
        property alias from: slider.from
        property alias to: slider.to
        property real value
        property string shownAs
        signal picked(real number)
        spacing: root.theme.spacing2
        Label { text: sliding.label; color: root.theme.foreground; Layout.preferredWidth: 84 }
        ThemedSlider {
            id: slider
            theme: root.theme
            focusPolicy: Qt.TabFocus
            Layout.fillWidth: true
            Layout.preferredWidth: 110
            value: sliding.value
            Accessible.name: sliding.label
            onMoved: sliding.picked(value)
        }
        Label { text: sliding.shownAs; color: root.theme.muted; font.features: { "tnum": 1 }; horizontalAlignment: Text.AlignRight; Layout.preferredWidth: 44 }
    }

    component MorePane: ColumnLayout {
        id: more
        spacing: root.theme.spacing2
        readonly property var look: root.look
        function rounded(value) { return String(Number(Number(value).toPrecision(3))) }
        RowLayout {
            visible: root.compact && more.look.hasWords === true
            spacing: root.theme.spacing2
            FontBox { Layout.fillWidth: true }
            FaceButtons {}
        }
        ThemedSegmentedControl {
            objectName: "styleAlign"
            visible: more.look.hasAlign === true
            theme: root.theme
            activeFocusOnTab: false
            Layout.fillWidth: true
            model: [qsTr("Left"), qsTr("Center"), qsTr("Right")]
            icons: ["styleLeft", "styleCentre", "styleRight"]
            currentIndex: more.look.align ?? 0
            onActivated: function(index) { root.set("align", index) }
        }
        PaneSlider {
            objectName: "styleLeading"
            visible: more.look.hasAlign === true
            label: qsTr("Line gap")
            from: 0.7
            to: 2
            value: more.look.leading ?? 1
            shownAs: qsTr("%1%").arg(Math.round(value * 100))
            onPicked: function(to) { root.set("leading", Math.round(to * 20) / 20) }
        }
        PaneSlider {
            objectName: "styleMargin"
            visible: more.look.hasWords === true && (more.look.fill !== "none" || (more.look.hasAlign === true && more.look.stroke !== "none"))
            label: qsTr("Margin")
            from: 0
            to: 3
            value: more.look.margin ?? 1
            shownAs: qsTr("%1%").arg(Math.round(value * 100))
            onPicked: function(to) { root.set("margin", Math.round(to * 20) / 20) }
        }
        PaneSlider {
            objectName: "styleCorner"
            visible: more.look.hasCorner === true && (more.look.cornerMost ?? 0) > 0 && (more.look.fill !== "none" || more.look.stroke !== "none")
            label: qsTr("Corners")
            from: 0
            to: Math.max(1e-6, more.look.cornerMost ?? 1)
            value: more.look.corner ?? 0
            shownAs: more.rounded(value)
            onPicked: function(to) { root.set("corner", Number(to.toPrecision(3))) }
        }
        PaneSlider {
            objectName: "styleTurn"
            visible: more.look.hasTurn === true
            label: qsTr("Angle")
            from: -180
            to: 180
            value: more.look.turn ?? 0
            shownAs: Math.round(value) + "°"
            onPicked: function(to) { root.set("turn", Math.abs(to) < 3 ? 0 : Math.round(to)) }
        }
        RowLayout {
            visible: more.look.hasOrder === true
            spacing: root.theme.spacing2
            ThemedButton { objectName: "styleFront"; theme: root.theme; focusPolicy: Qt.TabFocus; text: qsTr("To front"); Layout.fillWidth: true; onClicked: root.edit.reorder(true) }
            ThemedButton { objectName: "styleBack"; theme: root.theme; focusPolicy: Qt.TabFocus; text: qsTr("To back"); Layout.fillWidth: true; onClicked: root.edit.reorder(false) }
        }
        ThemedButton {
            objectName: "styleReset"
            theme: root.theme
            focusPolicy: Qt.TabFocus
            text: qsTr("Standard look")
            Layout.fillWidth: true
            onClicked: root.edit.resetLook()
        }
    }
}
