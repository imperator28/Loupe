import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import Loupe.App

ElevatedPanel {
    id: root
    property var controller
    // Rename the selected component, in the tree.
    signal renameRequested()
    readonly property var editor: controller && controller.assemblyEditor ? controller.assemblyEditor : null
    readonly property bool oneSelected: controller !== null && controller !== undefined && controller.selectedNodeCount === 1
                                        && controller.activeNodeId !== ""
    readonly property color foreground: theme ? theme.foreground : "transparent"
    readonly property color subduedForeground: theme ? theme.muted : "transparent"

    function materialIndex(materialId) {
        const options = controller ? controller.materials.materials : []
        for (let index = 0; index < options.length; ++index) {
            if (options[index].value === materialId) return index
        }
        return 0
    }

    function customMaterialIndex(materialId) {
        const options = controller ? controller.materials.materials : []
        let customIndex = 0
        for (let index = 0; index < options.length; ++index) {
            if (!options[index].custom) continue
            if (options[index].value === materialId) return customIndex
            ++customIndex
        }
        return 0
    }

    Flickable {
        id: scroller
        objectName: "propertiesScroller"
        anchors.fill: parent
        anchors.margins: root.theme.spacing3
        clip: true
        contentWidth: width
        contentHeight: rows.height
        boundsBehavior: Flickable.StopAtBounds
        interactive: contentHeight > height
        // In the margin beside the rows, not over them.
        ScrollBar.vertical: ScrollBar {
            parent: root
            x: root.width - width
            y: scroller.y
            height: scroller.height
            policy: scroller.interactive ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff
        }

        ColumnLayout {
            id: rows
            width: scroller.width
            // Fills a tall panel; taller than a short one, which then scrolls.
            height: Math.max(implicitHeight, scroller.height)
            spacing: root.theme.spacing2 + 2

            PanelTitle {
                theme: root.theme
                text: !controller || controller.selectedNodeCount === 0 ? qsTr("Document properties")
                      : controller.selectedNodeCount === 1 ? qsTr("Component properties") : qsTr("Selection properties")
            }
            // What the values below are of, and what a change to them applies to.
            RowLayout {
                Layout.fillWidth: true
                visible: selectionName.text.length > 0
                spacing: root.theme.spacing1
                Label {
                    id: selectionName
                    objectName: "selectionName"
                    Layout.fillWidth: true
                    visible: text.length > 0
                    text: {
                        const revision = root.editor ? root.editor.revision : 0
                        if (!controller || controller.activeNodeId === "" || controller.selectedNodeCount === 0) return ""
                        const name = controller.nodeDisplayName(controller.activeNodeId)
                        const others = controller.selectedNodeCount - 1
                        if (others === 0) return name
                        if (name.length === 0) return qsTr("%1 selected").arg(others + 1)
                        return others === 1 ? qsTr("%1 + 1 other").arg(name) : qsTr("%1 + %2 others").arg(name).arg(others)
                    }
                    elide: Text.ElideRight
                    color: root.foreground
                }
                IconButton {
                    objectName: "renameButton"
                    theme: root.theme
                    visible: root.oneSelected && root.editor !== null && root.editor.revision >= 0
                             && root.editor.canRename(root.controller.activeNodeId)
                    glyph: "rename"
                    Accessible.name: qsTr("Rename")
                    onClicked: root.renameRequested()
                    ThemedToolTip { theme: root.theme; text: qsTr("Rename (F2)"); visible: parent.hovered }
                }
            }
            // The file's own name, when another is given here.
            RowLayout {
                Layout.fillWidth: true
                visible: root.oneSelected && root.editor !== null && root.editor.revision >= 0
                         && root.editor.isRenamed(root.controller.activeNodeId)
                Label {
                    objectName: "originalName"
                    Layout.fillWidth: true
                    text: parent.visible ? qsTr("Original: %1").arg(root.editor.sourceName(root.controller.activeNodeId)) : ""
                    elide: Text.ElideRight
                    color: root.subduedForeground
                }
                ThemedButton {
                    objectName: "revertNameButton"
                    theme: root.theme
                    text: qsTr("Revert name")
                    onClicked: root.editor.revertName(root.controller.activeNodeId)
                }
            }
            Label {
                visible: controller && controller.activeNodeId !== ""
                text: qsTr("Surface area  %1 mm²").arg(Number(controller ? controller.activeSurfaceAreaMm2 : 0).toLocaleString(Qt.locale(), 'f', 2))
                color: root.subduedForeground
                Layout.fillWidth: true
            }
            Label {
                visible: controller && controller.activeNodeId !== ""
                text: qsTr("Volume  %1 mm³").arg(Number(controller ? controller.activeVolumeMm3 : 0).toLocaleString(Qt.locale(), 'f', 2))
                color: root.subduedForeground
                Layout.fillWidth: true
            }

            Label { visible: controller && controller.activeNodeId !== ""; text: qsTr("Assignment scope"); color: root.foreground }
            ThemedComboBox {
                id: assignmentScope
                theme: root.theme
                visible: controller && controller.activeNodeId !== ""
                Layout.fillWidth: true
                model: [{ text: qsTr("This occurrence"), value: "occurrence" }, { text: qsTr("All instances"), value: "definition" }]
                textRole: "text"
                valueRole: "value"
            }

            Label { visible: controller && controller.activeNodeId !== ""; text: qsTr("Material"); color: root.foreground }
            ThemedComboBox {
                id: materialSelector
                theme: root.theme
                visible: controller && controller.activeNodeId !== ""
                Layout.fillWidth: true
                textRole: "text"
                valueRole: "value"
                model: controller ? controller.materials.materials : []
                readonly property bool mixed: controller !== null && controller !== undefined && controller.activeMaterialMixed === true
                // No entry when the parts differ, so picking any one, "none" included, is a change.
                currentIndex: mixed ? -1 : root.materialIndex(controller ? controller.activeMaterialId : "")
                displayText: mixed ? qsTr("Mixed") : currentText
                objectName: "materialSelector"
                delegate: ItemDelegate {
                    required property var modelData
                    width: materialSelector.width
                    contentItem: RowLayout {
                        spacing: 8
                        Rectangle { implicitWidth: 12; implicitHeight: 12; color: modelData.color; border.color: root.theme.border; visible: modelData.value !== "" }
                        Label { text: modelData.text; color: root.foreground; Layout.fillWidth: true }
                    }
                }
                onActivated: function(index) {
                    if (controller) controller.assignActiveMaterial(currentValue, assignmentScope.currentValue)
                }
            }
            RowLayout {
                visible: controller && controller.activeNodeId !== ""
                Layout.fillWidth: true
                ThemedButton {
                    Layout.fillWidth: true
                    theme: root.theme
                    text: qsTr("Add material")
                    onClicked: materialDialog.open()
                }
                ThemedButton {
                    theme: root.theme
                    text: qsTr("Manage")
                    onClicked: materialManager.open()
                }
            }
            Label {
                visible: controller && controller.selectedNodeCount > 0
                text: qsTr("Estimated mass  %1").arg(controller ? controller.estimatedMassLabel : "")
                color: root.theme.accent
                font.bold: true
                Layout.fillWidth: true
            }

            Label { visible: controller && controller.activeNodeId !== ""; text: qsTr("Appearance"); color: root.foreground }
            RowLayout {
                visible: controller && controller.activeNodeId !== ""
                Layout.fillWidth: true
                ThemedButton {
                    id: appearanceSwatch
                    theme: root.theme
                    Layout.minimumWidth: 42
                    Layout.minimumHeight: 32
                    text: ""
                    readonly property bool mixed: controller !== null && controller !== undefined && controller.activeAppearanceMixed === true
                    Accessible.name: mixed ? qsTr("Body color, mixed") : qsTr("Body color")
                    background: Rectangle {
                        radius: 3
                        color: controller && controller.activeResolvedAppearanceColor.length > 0
                               ? controller.activeResolvedAppearanceColor : root.theme.neutralBody
                        border.color: root.theme.border
                        // Split between the selected parts' colours when they differ.
                        Row {
                            anchors.fill: parent
                            anchors.margins: 1
                            visible: appearanceSwatch.mixed
                            Repeater {
                                model: appearanceSwatch.mixed ? controller.activeAppearanceColors : []
                                delegate: Rectangle {
                                    required property string modelData
                                    width: parent.width / Math.max(1, controller.activeAppearanceColors.length)
                                    height: parent.height
                                    color: modelData.length > 0 ? modelData : root.theme.neutralBody
                                }
                            }
                        }
                    }
                    onClicked: appearanceDialog.open()
                    ThemedToolTip {
                        theme: root.theme
                        text: qsTr("Set body color")
                        visible: parent.hovered
                    }
                }
                ThemedButton {
                    theme: root.theme
                    text: qsTr("Clear")
                    enabled: controller && controller.activeAppearanceOverridden
                    onClicked: controller.clearActiveAppearanceColor(assignmentScope.currentValue)
                }
            }
            // Undoes the last material or colour change, on every part it was made to.
            RowLayout {
                objectName: "appearanceUndoRow"
                visible: controller && (controller.canUndoAppearance === true || controller.canRedoAppearance === true)
                Layout.fillWidth: true
                ThemedButton {
                    objectName: "undoAppearanceButton"
                    Layout.fillWidth: true
                    theme: root.theme
                    text: qsTr("Undo")
                    Accessible.name: qsTr("Undo material or colour change")
                    enabled: controller && controller.canUndoAppearance === true
                    onClicked: controller.undoAppearance()
                    ThemedToolTip { theme: root.theme; text: qsTr("Undo the last material or colour change"); visible: parent.hovered }
                }
                ThemedButton {
                    objectName: "redoAppearanceButton"
                    Layout.fillWidth: true
                    theme: root.theme
                    text: qsTr("Redo")
                    Accessible.name: qsTr("Redo material or colour change")
                    enabled: controller && controller.canRedoAppearance === true
                    onClicked: controller.redoAppearance()
                }
            }

            // How see-through the selection is. Make transparent starts it at the default;
            // all the way right makes it opaque again.
            Label { visible: controller && controller.activeNodeId !== ""; text: qsTr("Opacity"); color: root.foreground }
            RowLayout {
                visible: controller && controller.activeNodeId !== ""
                Layout.fillWidth: true
                spacing: root.theme.spacing2
                ThemedSlider {
                    id: opacitySlider
                    objectName: "opacitySlider"
                    theme: root.theme
                    Layout.fillWidth: true
                    Layout.minimumWidth: 80
                    from: 0.1
                    to: 1
                    stepSize: 0.05
                    value: controller && controller.visibilityRevision >= 0 && controller.selectedNodeCount >= 0
                           ? controller.selectionOpacity() : 1
                    Accessible.name: qsTr("Opacity")
                    onMoved: if (controller) controller.setSelectionOpacity(value)
                }
                Label {
                    id: opacityLabel
                    objectName: "opacityValue"
                    Layout.preferredWidth: Math.ceil(opacityMetrics.advanceWidth) + 1
                    horizontalAlignment: Text.AlignRight
                    text: qsTr("%1%").arg(Math.round(opacitySlider.value * 100))
                    color: root.subduedForeground
                    font.features: { "tnum": 1 }
                    TextMetrics { id: opacityMetrics; font: opacityLabel.font; text: qsTr("%1%").arg(100) }
                }
            }
            // Only for a transparent selection: edges on by default, off for a clean ghost.
            ThemedSwitch {
                objectName: "transparentEdgesSwitch"
                theme: root.theme
                visible: controller && controller.activeNodeId !== "" && opacitySlider.value < 0.995
                Layout.fillWidth: true
                text: qsTr("Show edges when transparent")
                checked: controller && controller.visibilityRevision >= 0 && controller.selectedNodeCount >= 0
                         ? controller.selectionShowsTransparentEdges() : true
                onToggled: if (controller) controller.setSelectionTransparentEdges(checked)
            }
            // Whether a click in the view takes the part. On by default, transparent or not; off,
            // clicks pass through it to what is behind (Fusion's Selectable, Rhino's Lock). The
            // tree still selects it, which is how it is turned back on.
            ThemedSwitch {
                objectName: "selectableSwitch"
                theme: root.theme
                visible: controller && controller.activeNodeId !== ""
                Layout.fillWidth: true
                text: qsTr("Selectable in the view")
                checked: controller && controller.visibilityRevision >= 0 && controller.selectedNodeCount >= 0
                         ? controller.selectionSelectable() : true
                onToggled: if (controller) controller.setSelectionSelectable(checked)
            }
            Label {
                Layout.fillWidth: true
                visible: controller && controller.activeNodeId !== "" && controller.visibilityRevision >= 0
                         && !controller.selectionSelectable()
                text: qsTr("Clicks in the view pass through to what is behind. Select it in the tree to change this.")
                wrapMode: Text.WordWrap
                color: root.subduedForeground
                font.pixelSize: root.theme.fontCaption
            }

            // Document-level: shown when nothing is selected, where this panel otherwise only
            // carries its title.
            ColumnLayout {
                objectName: "partColorControls"
                visible: controller && controller.selectedNodeCount === 0
                         && controller.documentState === AppState.TreeReady
                Layout.fillWidth: true
                spacing: root.theme.spacing2
                Label { text: qsTr("Part colours"); color: root.foreground }
                RowLayout {
                    Layout.fillWidth: true
                    ThemedComboBox {
                        id: partColorMode
                        objectName: "partColorMode"
                        theme: root.theme
                        Layout.fillWidth: true
                        textRole: "text"
                        valueRole: "value"
                        model: [{ text: qsTr("File colours"), value: "file" },
                                { text: qsTr("Auto · cool shades"), value: "shades" },
                                { text: qsTr("Auto · warm shades"), value: "warm" },
                                { text: qsTr("Auto · muted"), value: "muted" },
                                { text: qsTr("Auto · high contrast"), value: "vivid" }]
                        currentIndex: Math.max(0, indexOfValue(controller ? controller.partColorMode : "file"))
                        onActivated: if (controller) controller.partColorMode = currentValue
                    }
                    ThemedButton {
                        theme: root.theme
                        text: qsTr("Shuffle")
                        enabled: controller && controller.partColorMode !== "file"
                        onClicked: controller.shufflePartColors()
                        ThemedToolTip {
                            theme: root.theme
                            text: qsTr("Rearrange which part gets which colour")
                            visible: parent.hovered
                        }
                    }
                }
                ThemedCheckBox {
                    theme: root.theme
                    Layout.fillWidth: true
                    text: qsTr("Recolour parts with file colours")
                    visible: controller && controller.partColorMode !== "file"
                    checked: controller ? controller.recolorFileColors : false
                    onClicked: if (controller) controller.recolorFileColors = checked
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    visible: controller && controller.fileColorsUniform
                    text: controller && controller.partColorMode !== "file"
                          ? qsTr("This file gives every part the same colour, so automatic colours apply to all of them.")
                          : qsTr("This file gives every part the same colour. An automatic palette tells them apart.")
                    color: root.subduedForeground
                }

                // How long this file took to open, against the clock from opening it -- the
                // figures to set against another CAD program's. History lists every open.
                Rectangle {
                    Layout.fillWidth: true
                    Layout.topMargin: root.theme.spacing3
                    Layout.preferredHeight: 1
                    color: root.theme.border
                }
                RowLayout {
                    Layout.fillWidth: true
                    Label { text: qsTr("Opening time"); color: root.foreground; Layout.fillWidth: true }
                    Label {
                        visible: root.openTiming.cached === true
                        text: qsTr("from cache")
                        color: root.subduedForeground
                        font.pixelSize: root.theme.fontCaption
                    }
                }
                Repeater {
                    model: [{ key: "viewMs", label: qsTr("Ready to view"), hint: qsTr("The first parts are on screen; the model can be turned and zoomed") },
                            { key: "previewMs", label: qsTr("All parts shown"), hint: qsTr("Every part is on screen, at preview detail") },
                            { key: "fullMs", label: qsTr("Fully detailed"), hint: qsTr("Every part at full detail, ready to measure and export") }]
                    delegate: RowLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        Label {
                            Layout.fillWidth: true
                            text: modelData.label
                            color: root.subduedForeground
                            HoverHandler { id: timingHover }
                            ThemedToolTip { theme: root.theme; text: modelData.hint; visible: timingHover.hovered }
                        }
                        Label {
                            objectName: "openTiming-" + modelData.key
                            text: root.formatDuration(root.openTiming[modelData.key])
                            color: root.foreground
                            font.features: { "tnum": 1 }
                        }
                    }
                }
                ThemedButton {
                    objectName: "openHistoryButton"
                    theme: root.theme
                    Layout.topMargin: root.theme.spacing1
                    text: qsTr("Opening History…")
                    onClicked: openHistoryDialog.open()
                }
            }
            Item { Layout.fillHeight: true }
        }
    }

    // The right-click menus' Set colour… and Set material….
    function chooseColour() { appearanceDialog.open() }
    function chooseMaterial() {
        materialSelector.forceActiveFocus()
        materialSelector.popup.open()
    }

    readonly property var openTiming: controller ? controller.openTiming : ({})
    // 840 ms, 4.2 s, 1 min 12 s; a dash until reached.
    function formatDuration(ms) {
        if (ms === undefined || ms < 0) return root.openTiming.opening ? qsTr("…") : qsTr("—")
        if (ms < 1000) return qsTr("%1 ms").arg(Math.round(ms))
        if (ms < 60000) return qsTr("%1 s").arg((ms / 1000).toFixed(ms < 10000 ? 1 : 0))
        return qsTr("%1 min %2 s").arg(Math.floor(ms / 60000)).arg(Math.round((ms % 60000) / 1000))
    }

    OpenHistoryDialog {
        id: openHistoryDialog
        theme: root.theme
        history: controller ? controller.openHistory : null
        formatDuration: root.formatDuration
    }

    ThemedColorDialog {
        id: appearanceDialog
        theme: root.theme
        title: qsTr("Body color")
        selectedColor: controller && controller.activeResolvedAppearanceColor.length > 0
                       ? controller.activeResolvedAppearanceColor : root.theme.neutralBody
        onAccepted: if (controller) controller.setActiveAppearanceColor(pickedColor, assignmentScope.currentValue)
    }

    Dialog {
        id: materialDialog
        objectName: "newMaterialDialog"
        title: qsTr("New material")
        modal: true
        width: Math.min(420, Overlay.overlay.width - root.theme.spacing4 * 2)
        padding: root.theme.spacing4
        closePolicy: Popup.CloseOnEscape
        anchors.centerIn: Overlay.overlay
        palette {
            window: root.theme.surfaceRaised
            windowText: root.foreground
            base: root.theme.surface
            text: root.foreground
            button: root.theme.control
            buttonText: root.foreground
        }
        background: ElevatedPanel { theme: root.theme; cornerRadius: root.theme.radius4 }
        header: null
        footer: null
        property color materialColor: root.theme.accent
        readonly property bool validInput: materialName.text.trim().length > 0
                                                   && Number(materialDensity.text) > 0

        onOpened: {
            materialName.clear()
            materialDensity.text = "1.0"
            materialColor = root.theme.accent
            Qt.callLater(function() { materialName.forceActiveFocus() })
        }
        onAccepted: {
            if (!controller) return
            const id = controller.materials.addMaterial(materialName.text.trim(), Number(materialDensity.text), materialColor)
            if (id !== "") controller.assignActiveMaterial(id, assignmentScope.currentValue)
        }
        contentItem: ColumnLayout {
            width: materialDialog.availableWidth
            spacing: root.theme.spacing3

            Label {
                text: materialDialog.title
                color: root.foreground
                font.bold: true
                font.pixelSize: root.theme.fontTitle
                Layout.fillWidth: true
            }
            Label {
                text: qsTr("Add a reusable material to the library and apply it to the selected component.")
                color: root.subduedForeground
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }

            GridLayout {
                columns: 2
                columnSpacing: root.theme.spacing3
                rowSpacing: root.theme.spacing2
                Layout.fillWidth: true

                Label { text: qsTr("Name"); color: root.foreground; Layout.preferredWidth: 92 }
                ThemedTextField {
                    id: materialName
                    theme: root.theme
                    placeholderText: qsTr("Material name")
                    Layout.fillWidth: true
                }
                Label { text: qsTr("Density"); color: root.foreground }
                ThemedTextField {
                    id: materialDensity
                    theme: root.theme
                    inputMethodHints: Qt.ImhFormattedNumbersOnly
                    placeholderText: qsTr("g/cm³")
                    text: "1.0"
                    Layout.fillWidth: true
                }
                Label { text: qsTr("Color"); color: root.foreground }
                ThemedColorButton {
                    theme: root.theme
                    selectedColor: materialDialog.materialColor
                    Layout.fillWidth: true
                    onClicked: materialColorDialog.open()
                }
            }

            Rectangle {
                color: root.theme.border
                implicitHeight: 1
                Layout.fillWidth: true
            }

            RowLayout {
                spacing: root.theme.spacing2
                Layout.fillWidth: true

                Item { Layout.fillWidth: true }
                ThemedButton {
                    theme: root.theme
                    text: qsTr("Cancel")
                    onClicked: materialDialog.reject()
                }
                ThemedButton {
                    theme: root.theme
                    primary: true
                    text: qsTr("Create")
                    enabled: materialDialog.validInput
                    onClicked: materialDialog.accept()
                }
            }
        }
    }

    ThemedColorDialog {
        id: materialColorDialog
        theme: root.theme
        title: qsTr("Material color")
        selectedColor: materialDialog.materialColor
        onAccepted: materialDialog.materialColor = pickedColor
    }

    Dialog {
        id: materialManager
        objectName: "materialManagerDialog"
        title: qsTr("Custom materials")
        modal: true
        width: Math.min(460, Overlay.overlay.width - root.theme.spacing4 * 2)
        padding: root.theme.spacing4
        closePolicy: Popup.CloseOnEscape
        anchors.centerIn: Overlay.overlay
        palette {
            window: root.theme.surfaceRaised
            windowText: root.foreground
            base: root.theme.surface
            text: root.foreground
            button: root.theme.control
            buttonText: root.foreground
        }
        background: ElevatedPanel { theme: root.theme; cornerRadius: root.theme.radius4 }
        header: null
        footer: null
        property color materialColor: root.theme.accent
        property var customMaterials: {
            if (!controller) return []
            return controller.materials.materials.filter(function(item) { return item.custom === true })
        }
        function loadMaterial(index) {
            if (index < 0 || index >= customMaterials.length) {
                managerName.text = ""
                managerDensity.text = "1.0"
                materialColor = root.theme.accent
                return
            }
            const material = customMaterials[index]
            managerName.text = material.text
            managerDensity.text = Number(material.density).toString()
            materialColor = material.color
        }
        onOpened: {
            materialPicker.currentIndex = materialManager.customMaterials.length > 0 ? 0 : -1
            loadMaterial(materialPicker.currentIndex)
        }
        contentItem: ColumnLayout {
            width: materialManager.availableWidth
            spacing: root.theme.spacing3

            Label {
                text: materialManager.title
                color: root.foreground
                font.bold: true
                font.pixelSize: root.theme.fontTitle
                Layout.fillWidth: true
            }
            Label {
                text: qsTr("Edit or remove materials saved in your local library.")
                color: root.subduedForeground
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }

            Label { text: qsTr("Material"); color: root.foreground }
            ThemedComboBox {
                id: materialPicker
                theme: root.theme
                Layout.fillWidth: true
                model: materialManager.customMaterials
                textRole: "text"
                valueRole: "value"
                onActivated: materialManager.loadMaterial(currentIndex)
            }
            Label {
                visible: materialManager.customMaterials.length === 0
                text: qsTr("No custom materials yet. Create one from the component properties panel.")
                color: root.subduedForeground
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }

            GridLayout {
                columns: 2
                columnSpacing: root.theme.spacing3
                rowSpacing: root.theme.spacing2
                enabled: materialManager.customMaterials.length > 0
                Layout.fillWidth: true

                Label { text: qsTr("Name"); color: root.foreground; Layout.preferredWidth: 92 }
                ThemedTextField {
                    id: managerName
                    theme: root.theme
                    Layout.fillWidth: true
                }
                Label { text: qsTr("Density"); color: root.foreground }
                ThemedTextField {
                    id: managerDensity
                    theme: root.theme
                    inputMethodHints: Qt.ImhFormattedNumbersOnly
                    placeholderText: qsTr("g/cm³")
                    Layout.fillWidth: true
                }
                Label { text: qsTr("Color"); color: root.foreground }
                ThemedColorButton {
                    theme: root.theme
                    selectedColor: materialManager.materialColor
                    Layout.fillWidth: true
                    onClicked: managerColorDialog.open()
                }
            }

            Rectangle {
                color: root.theme.border
                implicitHeight: 1
                Layout.fillWidth: true
            }

            RowLayout {
                spacing: root.theme.spacing2
                Layout.fillWidth: true

                ThemedButton {
                    theme: root.theme
                    destructive: true
                    text: qsTr("Delete")
                    enabled: materialManager.customMaterials.length > 0
                    onClicked: deleteMaterialDialog.open()
                }
                Item { Layout.fillWidth: true }
                ThemedButton {
                    theme: root.theme
                    text: qsTr("Close")
                    onClicked: materialManager.close()
                }
                ThemedButton {
                    theme: root.theme
                    primary: true
                    text: qsTr("Save changes")
                    enabled: materialManager.customMaterials.length > 0
                             && managerName.text.trim().length > 0
                             && Number(managerDensity.text) > 0
                    onClicked: {
                        if (!controller) return
                        const material = materialManager.customMaterials[materialPicker.currentIndex]
                        controller.materials.updateMaterial(material.value, managerName.text.trim(), Number(managerDensity.text), materialManager.materialColor)
                    }
                }
            }
        }
    }

    ThemedColorDialog {
        id: managerColorDialog
        theme: root.theme
        title: qsTr("Material color")
        selectedColor: materialManager.materialColor
        onAccepted: materialManager.materialColor = pickedColor
    }

    Dialog {
        id: deleteMaterialDialog
        title: qsTr("Delete custom material?")
        modal: true
        width: 340
        anchors.centerIn: Overlay.overlay
        palette.window: root.theme.surfaceRaised
        palette.windowText: root.foreground
        palette.base: root.theme.surface
        palette.text: root.foreground
        palette.button: root.theme.control
        palette.buttonText: root.foreground
        background: ElevatedPanel { theme: root.theme; cornerRadius: root.theme.radius4 }
        header: null
        footer: Item {
            implicitHeight: deleteDialogFooter.implicitHeight + root.theme.spacing3 * 2
            RowLayout {
                id: deleteDialogFooter
                anchors.fill: parent
                anchors.margins: root.theme.spacing3
                spacing: root.theme.spacing2
                Item { Layout.fillWidth: true }
                ThemedButton { theme: root.theme; text: qsTr("Cancel"); onClicked: deleteMaterialDialog.reject() }
                ThemedButton { theme: root.theme; destructive: true; text: qsTr("Delete"); onClicked: deleteMaterialDialog.accept() }
            }
        }
        contentItem: ColumnLayout {
            width: deleteMaterialDialog.availableWidth
            spacing: 10
            Label { text: deleteMaterialDialog.title; color: root.foreground; font.bold: true; font.pixelSize: root.theme.fontTitle; wrapMode: Text.WordWrap; Layout.fillWidth: true }
            Label {
                text: qsTr("Components using this material will return to their next available appearance.")
                wrapMode: Text.WordWrap
                color: root.foreground
                Layout.fillWidth: true
            }
        }
        onAccepted: {
            if (!controller || materialPicker.currentIndex < 0) return
            const removedIndex = materialPicker.currentIndex
            const material = materialManager.customMaterials[materialPicker.currentIndex]
            controller.materials.removeMaterial(material.value)
            Qt.callLater(function() {
                const nextIndex = Math.min(removedIndex, materialManager.customMaterials.length - 1)
                materialPicker.currentIndex = nextIndex
                materialManager.loadMaterial(nextIndex)
            })
        }
    }
}
