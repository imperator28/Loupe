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
    readonly property bool wanted: look.color !== undefined
    readonly property bool compact: available < 620
    // The keyboard goes back to the drawing, or the text being typed.
    signal finished()

    width: row.implicitWidth + 2 * 6
    height: row.implicitHeight + 2 * 5
    radius: 9
    color: theme.viewportToolbarFill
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
        spacing: 2

        Item {
            id: fontSection
            visible: root.look.hasWords === true && !root.compact
            implicitWidth: 138
            implicitHeight: 44
            FontBox { width: parent.width }
            Caption { text: qsTr("Font") }
        }
        Gap { visible: fontSection.visible }
        Item {
            visible: root.look.hasWords === true
            implicitWidth: sizes.implicitWidth
            implicitHeight: 44
            RowLayout {
                id: sizes
                spacing: 1
                SmallButton {
                    objectName: "styleSmaller"
                    glyph: "styleSmaller"
                    hint: qsTr("Smaller text (Ctrl+Shift+,)")
                    onClicked: root.edit.stepSize(-1)
                }
                SizeField {}
                SmallButton {
                    objectName: "styleLarger"
                    glyph: "styleLarger"
                    hint: qsTr("Larger text (Ctrl+Shift+.)")
                    onClicked: root.edit.stepSize(1)
                }
            }
            Caption { text: qsTr("Size") }
        }
        Item {
            id: faceSection
            visible: root.look.hasWords === true && !root.compact
            implicitWidth: faces.implicitWidth
            implicitHeight: 44
            RowLayout {
                id: faces
                spacing: 1
                FaceButtons {}
            }
            Caption { text: qsTr("Style") }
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

    component Caption: Label {
        y: 29
        width: parent.width
        horizontalAlignment: Text.AlignHCenter
        color: root.theme.muted
        font.pixelSize: root.theme.fontCaption
    }
    component Gap: Rectangle {
        Layout.leftMargin: 4
        Layout.rightMargin: 4
        implicitWidth: 1
        implicitHeight: 30
        color: root.theme.viewportToolbarHairline
    }

    component SmallButton: IconButton {
        property string hint
        property bool lit: false
        theme: root.theme
        checked: lit
        checkedFill: root.theme.viewportToolbarActive
        // The text being typed keeps the keyboard.
        focusPolicy: Qt.TabFocus
        iconSize: 18
        Accessible.name: hint
        ThemedToolTip { theme: root.theme; text: parent.hint; visible: parent.hovered && parent.hint.length > 0 }
    }
    component FaceButtons: RowLayout {
        spacing: 1
        SmallButton {
            objectName: "styleBold"
            glyph: "styleBold"
            hint: qsTr("Bold (Ctrl+B)")
            lit: root.look.bold === true
            onClicked: root.set("bold", !root.look.bold)
        }
        SmallButton {
            objectName: "styleItalic"
            glyph: "styleItalic"
            hint: qsTr("Italic (Ctrl+I)")
            lit: root.look.italic === true
            onClicked: root.set("italic", !root.look.italic)
        }
    }

    component SizeField: ThemedTextField {
        id: size
        objectName: "styleSize"
        readonly property string current: root.look.size === undefined ? "" : String(Number(root.look.size.toPrecision(3)))
        theme: root.theme
        implicitWidth: 46
        implicitHeight: 28
        leftPadding: 4
        rightPadding: 4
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

    component FontBox: ThemedComboBox {
        id: fonts
        objectName: "styleFont"
        readonly property string current: root.look.font ?? ""
        theme: root.theme
        implicitHeight: 28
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

    // A symbol with its name underneath, as in the dock.
    component BarButton: ThemedToolButton {
        id: button
        property string glyph
        property string hint
        property bool lit: false
        property string swatch
        property string value
        theme: root.theme
        checked: lit
        checkedFill: root.theme.viewportToolbarActive
        focusPolicy: Qt.TabFocus
        implicitWidth: Math.max(48, caption.implicitWidth + 10)
        implicitHeight: 44
        leftPadding: 0
        rightPadding: 0
        topPadding: 0
        bottomPadding: 0
        Accessible.name: text
        contentItem: Item {
            ToolIcon {
                visible: button.glyph.length > 0
                anchors.horizontalCenter: parent.horizontalCenter
                y: 4
                width: 20
                height: 20
                name: button.glyph
                color: root.theme.foreground
            }
            Swatch {
                visible: button.swatch.length > 0
                anchors.horizontalCenter: parent.horizontalCenter
                y: 4
                kind: button.swatch
                value: button.value
            }
            Label {
                id: caption
                y: 29
                anchors.horizontalCenter: parent.horizontalCenter
                text: button.text
                color: button.lit ? root.theme.foreground : root.theme.muted
                font.pixelSize: root.theme.fontCaption
            }
        }
        ThemedToolTip { theme: root.theme; text: button.hint; visible: button.hovered && !button.lit && button.hint.length > 0 }
    }
    // The colour something has now, drawn as what it colours.
    component Swatch: Item {
        id: swatch
        property string kind
        property string value
        readonly property color shade: value === "none" || value === "" ? root.theme.muted : root.shown(value)
        width: 20
        height: 20
        Rectangle {
            visible: swatch.kind === "fill" || swatch.kind === "stroke"
            anchors.fill: parent
            anchors.margins: 1
            radius: 5
            color: swatch.kind === "fill" && swatch.value !== "none" ? swatch.shade : "transparent"
            border.width: swatch.kind === "stroke" && swatch.value !== "none" ? 3 : 1
            border.color: swatch.kind === "stroke" ? swatch.shade : root.theme.borderPanel
        }
        // None.
        Rectangle {
            visible: swatch.value === "none"
            anchors.centerIn: parent
            width: 18
            height: 1.5
            rotation: -45
            antialiasing: true
            color: root.theme.muted
        }
        Rectangle {
            visible: swatch.kind === "line"
            anchors.centerIn: parent
            width: 22
            height: 4
            radius: 2
            rotation: -45
            antialiasing: true
            color: swatch.shade
        }
        ToolIcon { visible: swatch.kind === "text"; x: 2; y: -1; width: 16; height: 16; name: "styleLetter"; color: root.theme.foreground }
        Rectangle { visible: swatch.kind === "text"; x: 1; y: 16; width: 18; height: 4; radius: 1; color: swatch.shade }
    }

    component PaneButton: BarButton {
        id: opener
        property alias pane: paneLoader.sourceComponent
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
