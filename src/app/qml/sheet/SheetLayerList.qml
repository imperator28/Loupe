import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../inspect"

// The layers. A click selects, with Ctrl or Shift several; the eye hides; the colour opens what
// a layer is drawn in; a double click renames. The rest is in the menu of a row.
ListView {
    id: root

    required property QtObject theme
    property QtObject sheet: null
    readonly property QtObject layers: sheet ? sheet.layers : null
    readonly property QtObject edit: sheet ? sheet.edit : null
    property var chosen: [] // by number
    property int from: -1   // where a selection with Shift starts
    property int renaming: -1
    signal editing()        // something is about to be changed
    signal said(string text, bool failed)

    clip: true
    boundsBehavior: Flickable.StopAtBounds
    activeFocusOnTab: true
    model: layers
    ScrollIndicator.vertical: ScrollIndicator {}

    function isChosen(number) { return chosen.indexOf(number) >= 0 }
    function choose(number, modifiers) {
        forceActiveFocus()
        if ((modifiers & Qt.ShiftModifier) && from >= 0 && layers.rowOf(from) >= 0) {
            const a = layers.rowOf(from), b = layers.rowOf(number)
            const all = []
            for (let row = Math.min(a, b); row <= Math.max(a, b); ++row) all.push(itemAtIndex(row) ? itemAtIndex(row).number : -1)
            chosen = all.filter(one => one >= 0)
            return
        }
        from = number
        if (modifiers & (Qt.ControlModifier | Qt.MetaModifier)) chosen = isChosen(number) ? chosen.filter(one => one !== number) : chosen.concat([number])
        else chosen = [number]
    }
    // What a command on a row is for: all that are selected when it is one of them.
    function meant(number) {
        if (!isChosen(number)) { chosen = [number]; from = number }
        return chosen
    }
    function add() {
        editing()
        const number = layers.add()
        if (number < 0) return
        chosen = [number]
        from = number
        positionViewAtIndex(layers.rowOf(number), ListView.Contain)
        renaming = number
    }
    function rename(number, name) {
        if (renaming !== number) return
        renaming = -1
        editing()
        const why = layers.rename(number, name)
        if (why.length > 0) said(why, true)
        forceActiveFocus()
    }
    function remove(numbers) {
        const before = layers.count
        const only = numbers.length === 1 && itemAtIndex(layers.rowOf(numbers[0])) ? itemAtIndex(layers.rowOf(numbers[0])).name : ""
        editing()
        layers.remove(numbers)
        const gone = before - layers.count
        chosen = []
        if (gone === 0) said(qsTr("CAD needs this layer, so it cannot be deleted."), true)
        else said(gone === 1 && only.length > 0 ? qsTr("Deleted %1 and everything on it. Undo brings it back.").arg(only)
                                                : qsTr("Deleted %1 layers and everything on them. Undo brings them back.").arg(gone), false)
        forceActiveFocus()
    }

    Keys.onPressed: function(event) {
        if (chosen.length === 0 || renaming >= 0) return
        const row = itemAtIndex(layers.rowOf(chosen[chosen.length - 1]))
        if ((event.key === Qt.Key_F2 || event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && row && !row.fixed) renaming = row.number
        else if (event.key === Qt.Key_Delete || event.key === Qt.Key_Backspace) remove(chosen)
        else if (event.key === Qt.Key_Space && row) layers.setShown(row.index, !row.shown)
        else if (event.key === Qt.Key_Escape) chosen = []
        else if ((event.key === Qt.Key_Up || event.key === Qt.Key_Down) && row) {
            const next = itemAtIndex(Math.max(0, Math.min(count - 1, row.index + (event.key === Qt.Key_Up ? -1 : 1))))
            if (next) { chosen = [next.number]; from = next.number; positionViewAtIndex(next.index, ListView.Contain) }
        } else return
        event.accepted = true
    }

    ThemedColorDialog {
        id: customColor
        property var numbers: []
        theme: root.theme
        title: qsTr("Layer color")
        onAccepted: { root.editing(); root.layers.setColor(numbers, pickedColor.toString()) }
        onClosed: root.forceActiveFocus()
    }

    delegate: ItemDelegate {
        id: layerRow
        objectName: "sheetLayer"
        required property int index
        required property int number
        required property int line
        required property string name
        required property string swatch
        required property bool shown
        required property bool fixed
        readonly property bool chosen: root.isChosen(number)
        readonly property bool renaming: root.renaming === number
        readonly property bool drawnOn: root.layers !== null && root.layers.drawnOn === number
        readonly property bool busy: hovered || menu.visible || look.visible
        width: root.width
        height: root.theme.rowCompact
        topPadding: 0
        bottomPadding: 0
        leftPadding: 0
        rightPadding: 0
        focusPolicy: Qt.NoFocus
        Accessible.name: name
        Accessible.description: shown ? qsTr("Shown") : qsTr("Hidden")
        onClicked: if (!renaming) root.choose(number, picked.modifiers)
        onDoubleClicked: if (!fixed) root.renaming = number
        TapHandler {
            id: picked
            property int modifiers: Qt.NoModifier
            acceptedButtons: Qt.LeftButton
            gesturePolicy: TapHandler.DragThreshold
            onPressedChanged: if (pressed) modifiers = point.modifiers
        }
        TapHandler { acceptedButtons: Qt.RightButton; onTapped: { root.meant(layerRow.number); menu.popup() } }

        contentItem: RowLayout {
            spacing: 0
            ThemedToolButton {
                id: swatchButton
                objectName: "layerSwatch"
                theme: root.theme
                focusPolicy: Qt.NoFocus
                implicitWidth: 26
                implicitHeight: 24
                cornerRadius: root.theme.radius1
                Accessible.name: qsTr("Color and line of %1").arg(layerRow.name)
                onClicked: { root.meant(layerRow.number); look.open() }
                contentItem: Item {
                    opacity: layerRow.shown ? 1 : 0.35
                    Rectangle {
                        anchors.centerIn: parent
                        width: 12
                        height: 12
                        radius: 3
                        color: layerRow.swatch.length > 0 ? layerRow.swatch : root.theme.foreground
                        border.color: root.theme.borderPanel
                    }
                }
            }
            Label {
                Layout.fillWidth: true
                Layout.leftMargin: 2
                visible: !layerRow.renaming
                text: layerRow.name
                color: layerRow.shown ? root.theme.foreground : root.theme.muted
                elide: Text.ElideMiddle
            }
            Loader {
                Layout.fillWidth: true
                Layout.rightMargin: 4
                active: layerRow.renaming
                visible: active
                sourceComponent: ThemedTextField {
                    objectName: "layerName"
                    theme: root.theme
                    implicitHeight: 24
                    leftPadding: 4
                    rightPadding: 4
                    topPadding: 0
                    bottomPadding: 0
                    text: layerRow.name
                    selectByMouse: true
                    Accessible.name: qsTr("Layer name")
                    Component.onCompleted: { forceActiveFocus(); selectAll() }
                    onAccepted: root.rename(layerRow.number, text)
                    onActiveFocusChanged: if (!activeFocus) root.rename(layerRow.number, text)
                    Keys.onEscapePressed: { root.renaming = -1; root.forceActiveFocus() }
                }
            }
            ToolIcon {
                objectName: "layerDrawnOn"
                visible: layerRow.drawnOn && !layerRow.renaming
                implicitWidth: 14
                implicitHeight: 14
                Layout.rightMargin: 4
                strokeWidth: 1.25
                name: "toolbarEdit"
                color: root.theme.accent
                HoverHandler { id: penHover }
                ThemedToolTip { theme: root.theme; text: qsTr("What you add goes on this layer"); visible: penHover.hovered }
            }
            RowButton {
                objectName: "layerMore"
                visible: layerRow.busy && !layerRow.renaming
                glyph: "styleMore"
                hint: qsTr("More")
                onClicked: { root.meant(layerRow.number); menu.popup(this, 0, height) }
            }
            RowButton {
                objectName: "layerEye"
                opacity: !layerRow.shown || layerRow.busy || visualFocus ? 1 : 0
                glyph: layerRow.shown ? "eye" : "hide"
                hint: layerRow.shown ? qsTr("Hide") : qsTr("Show")
                onClicked: root.layers.setShown(layerRow.index, !layerRow.shown)
            }
        }
        background: Rectangle {
            radius: root.theme.radius1
            color: layerRow.chosen ? root.theme.selection : layerRow.hovered ? root.theme.accentTint : "transparent"
        }

        ThemedMenu {
            id: menu
            theme: root.theme
            ThemedMenuItem { objectName: "layerRename"; theme: root.theme; text: qsTr("Rename"); enabled: !layerRow.fixed; onTriggered: root.renaming = layerRow.number }
            ThemedMenuItem { theme: root.theme; text: qsTr("Color and line…"); onTriggered: look.open() }
            ThemedMenuSeparator { theme: root.theme }
            ThemedMenuItem {
                objectName: "layerDrawOn"
                theme: root.theme
                text: layerRow.drawnOn ? qsTr("Stop adding to this layer") : qsTr("Add to this layer")
                onTriggered: { root.editing(); root.layers.drawnOn = layerRow.drawnOn ? -1 : layerRow.number }
            }
            ThemedMenuItem {
                objectName: "layerMoveHere"
                theme: root.theme
                text: qsTr("Move selection here")
                enabled: root.edit !== null && root.edit.selectedCount > 0
                onTriggered: root.layers.moveSelectionTo(layerRow.number)
            }
            ThemedMenuItem { objectName: "layerSelect"; theme: root.theme; text: qsTr("Select what is on it"); enabled: layerRow.shown; onTriggered: { root.editing(); root.layers.selectOn(layerRow.number) } }
            ThemedMenuSeparator { theme: root.theme }
            ThemedMenuItem { objectName: "onlyLayer"; theme: root.theme; text: qsTr("Show only this"); enabled: root.count > 1; onTriggered: root.layers.showOnly(layerRow.index) }
            ThemedMenuItem {
                objectName: "layerDelete"
                theme: root.theme
                text: root.chosen.length > 1 ? qsTr("Delete %1 layers").arg(root.chosen.length) : qsTr("Delete layer")
                enabled: root.chosen.length > 1 || !layerRow.fixed
                onTriggered: root.remove(root.chosen)
            }
        }

        Popup {
            id: look
            objectName: "layerLook"
            y: layerRow.height + 2
            x: 4
            margins: 8
            padding: root.theme.spacing3
            background: ElevatedPanel { theme: root.theme; flat: true; cornerRadius: root.theme.radius4 }
            enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: root.theme.durFast } }
            contentItem: ColumnLayout {
                spacing: root.theme.spacing3
                GridLayout {
                    columns: 5
                    columnSpacing: 2
                    rowSpacing: 2
                    Repeater {
                        model: root.edit ? root.edit.colors.concat(["custom"]) : []
                        delegate: ThemedToolButton {
                            id: choice
                            required property string modelData
                            readonly property bool isCustom: modelData === "custom"
                            readonly property string now: layerRow.swatch.length > 0 ? layerRow.swatch.toUpperCase() : "INK"
                            objectName: "layerColor-" + modelData
                            theme: root.theme
                            focusPolicy: Qt.TabFocus
                            implicitWidth: 32
                            implicitHeight: 28
                            checked: modelData.toUpperCase() === now
                            checkedFill: root.theme.viewportToolbarActive
                            Accessible.name: isCustom ? qsTr("Custom color") : modelData === "ink" ? qsTr("Ink") : modelData
                            onClicked: {
                                if (isCustom) {
                                    customColor.numbers = root.chosen
                                    customColor.selectedColor = layerRow.swatch.length > 0 ? layerRow.swatch : root.theme.foreground
                                    look.close()
                                    customColor.open()
                                    return
                                }
                                root.editing()
                                root.layers.setColor(root.chosen, modelData)
                            }
                            contentItem: Item {
                                Rectangle {
                                    visible: !choice.isCustom
                                    anchors.centerIn: parent
                                    width: 18
                                    height: 18
                                    radius: 9
                                    color: choice.isCustom ? "transparent" : choice.modelData === "ink" ? root.theme.foreground : choice.modelData
                                    border.width: 1
                                    border.color: choice.checked ? root.theme.accent : root.theme.borderPanel
                                }
                                ToolIcon { visible: choice.isCustom; anchors.centerIn: parent; width: 14; height: 14; name: "add"; color: root.theme.foreground }
                            }
                            ThemedToolTip { theme: root.theme; text: choice.Accessible.name; visible: choice.hovered && (choice.isCustom || choice.modelData === "ink") }
                        }
                    }
                }
                ThemedComboBox {
                    objectName: "layerLine"
                    theme: root.theme
                    Layout.fillWidth: true
                    implicitHeight: 28
                    model: root.layers ? root.layers.lines : []
                    currentIndex: layerRow.line
                    Accessible.name: qsTr("Line")
                    onActivated: function(index) {
                        root.editing()
                        root.layers.setLine(root.chosen, index)
                    }
                }
            }
        }
    }

    component RowButton: ThemedToolButton {
        id: rowButton
        property string glyph
        property string hint
        theme: root.theme
        focusPolicy: Qt.TabFocus
        implicitWidth: 26
        implicitHeight: 24
        cornerRadius: root.theme.radius1
        padding: 0
        leftPadding: 0
        rightPadding: 0
        Accessible.name: hint
        contentItem: Item { ToolIcon { anchors.centerIn: parent; width: 16; height: 16; name: rowButton.glyph; color: root.theme.muted } }
        ThemedToolTip { theme: root.theme; text: rowButton.hint; visible: rowButton.hovered }
    }
}
