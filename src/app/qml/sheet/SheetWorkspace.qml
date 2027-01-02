import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import Loupe.App
import "../inspect"

// A DXF or DWG, flat: its pages and layers where a model has its tree, and the drawing beside
// them, ready to measure. Nothing of the 3D tools is here, since there is no model.
Item {
    id: root

    required property ApplicationController controller
    required property QtObject theme
    property QtObject preferences: null
    readonly property QtObject sheet: controller ? controller.sheet : null
    readonly property var pages: sheet ? sheet.pages : []
    readonly property QtObject measure: sheet ? sheet.measure : null
    readonly property QtObject edit: sheet ? sheet.edit : null
    readonly property bool editing: edit !== null && edit.active
    readonly property bool typing: edit !== null && edit.typing.text !== undefined
    // The Capture or the Export PDF window: "capture", "pdf" or neither.
    property string sending: ""
    // The Measure window: opens with the first thing measured, or from the toolbar.
    property bool measuring: false
    readonly property bool failed: controller && !sheet.loading && !sheet.ready && controller.errorMessage.length > 0

    // The keys work from the start, without a click on the drawing first.
    readonly property bool inUse: visible && sheet !== null && sheet.ready
    onInUseChanged: if (inUse) view.forceActiveFocus()
    Component.onCompleted: if (inUse) view.forceActiveFocus()

    // Wherever the focus is, but for text being typed.
    Shortcut { sequence: "F"; enabled: root.inUse && !root.typing; onActivated: view.fit() }
    Shortcut { sequence: "PgUp"; enabled: root.inUse && !root.typing; onActivated: root.stepPage(-1) }
    Shortcut { sequence: "PgDown"; enabled: root.inUse && !root.typing; onActivated: root.stepPage(1) }
    Shortcut { sequences: [StandardKey.Undo]; enabled: root.inUse && !root.typing && root.edit.canUndo; onActivated: root.edit.undo() }
    Shortcut { sequences: [StandardKey.Redo]; enabled: root.inUse && !root.typing && root.edit.canRedo; onActivated: root.edit.redo() }

    function startEditing() {
        stopMeasuring()
        sending = ""
        edit.active = true
        view.forceActiveFocus()
    }
    function pickTool(name) {
        edit.tool = name
        view.forceActiveFocus()
    }
    // "capture" or "pdf", from the toolbar or the File menu.
    function send(what) {
        edit.active = false
        stopMeasuring()
        sending = sending === what && what === "capture" ? "" : what
    }
    function chooseDxf() { saveDialog.ask("dxf") }
    function savePicture() { saveDialog.ask("png") }
    function takePicture(to) {
        const from = capturePanel.viewOnly ? view.fromScreen(0, view.height) : Qt.point(0, 0)
        const upTo = capturePanel.viewOnly ? view.fromScreen(view.width, 0) : Qt.point(0, 0)
        sheet.capturePicture(to, from.x, from.y, upTo.x - from.x, upTo.y - from.y, Math.max(view.width, view.height), capturePanel.lines)
    }
    FileDialog {
        id: saveDialog
        property string kind: "dxf"
        fileMode: FileDialog.SaveFile
        defaultSuffix: kind
        nameFilters: kind === "dxf" ? [qsTr("DXF drawing (*.dxf)")] : kind === "pdf" ? [qsTr("PDF document (*.pdf)")] : [qsTr("PNG picture (*.png)")]
        title: kind === "dxf" ? qsTr("Export as DXF") : kind === "pdf" ? qsTr("Export as PDF") : qsTr("Save picture")
        function ask(what) {
            kind = what
            selectedFile = root.sheet.suggestedFile(what)
            open()
        }
        onAccepted: {
            if (kind === "dxf") root.sheet.exportDxf(selectedFile)
            else if (kind === "pdf") root.sheet.exportPdf(selectedFile, pdfPanel.allPages, pdfPanel.paper)
            else root.takePicture(selectedFile)
        }
    }
    Connections {
        target: root.sheet
        function onExported(ok, message, file) {
            notice.failed = !ok
            notice.text = message
            if (ok && root.sending !== "capture") root.sending = ""
            if (ok) noticeTimer.restart(); else noticeTimer.stop()
        }
        function onPageChanged() { scaleRow.asking = false }
    }

    Connections {
        target: root.measure
        function onChanged() {
            if (root.measure.pickedEntities.length > 0 || root.measure.resultText.length > 0) {
                root.sending = ""
                root.measuring = true
            }
        }
    }
    function stopMeasuring() {
        measuring = false
        measure.setModeName("auto")
        measure.clearPicks()
    }

    function stepPage(by) {
        const next = sheet.page + by
        if (next >= 0 && next < pages.length) sheet.page = next
    }

    RowLayout {
        id: workspaceRow
        anchors.fill: parent
        anchors.margins: root.theme.spacing3
        spacing: root.theme.spacing3

        ElevatedPanel {
            id: sidePanel
            objectName: "sheetPanel"
            theme: root.theme
            Layout.preferredWidth: sideSplitter.effectiveWidth
            Layout.fillWidth: false
            Layout.fillHeight: true

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: root.theme.spacing3
                spacing: root.theme.spacing2

                // Only for a file that has more than one page.
                PanelTitle {
                    theme: root.theme
                    visible: root.pages.length > 1
                    text: qsTr("Pages")
                    detail: qsTr("%1 of %2").arg(root.sheet ? root.sheet.page + 1 : 0).arg(root.pages.length)
                    IconButton {
                        objectName: "previousPage"
                        theme: root.theme
                        glyph: "chevronUp"
                        enabled: root.sheet && root.sheet.page > 0
                        Accessible.name: qsTr("Previous page")
                        onClicked: root.stepPage(-1)
                        ThemedToolTip { theme: root.theme; text: qsTr("Previous page (Page Up)"); visible: parent.hovered }
                    }
                    IconButton {
                        objectName: "nextPage"
                        theme: root.theme
                        glyph: "chevronDown"
                        enabled: root.sheet && root.sheet.page < root.pages.length - 1
                        Accessible.name: qsTr("Next page")
                        onClicked: root.stepPage(1)
                        ThemedToolTip { theme: root.theme; text: qsTr("Next page (Page Down)"); visible: parent.hovered }
                    }
                }
                ListView {
                    id: pageList
                    objectName: "sheetPages"
                    Layout.fillWidth: true
                    // Up to eight; more scroll, so the layers keep their room.
                    Layout.preferredHeight: Math.min(8.5, count) * root.theme.rowCompact
                    Layout.maximumHeight: sidePanel.height * 0.45
                    visible: root.pages.length > 1
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    model: root.pages
                    currentIndex: root.sheet ? root.sheet.page : 0
                    onCurrentIndexChanged: positionViewAtIndex(currentIndex, ListView.Contain)
                    ScrollIndicator.vertical: ScrollIndicator {}
                    delegate: ItemDelegate {
                        id: pageRow
                        objectName: "sheetPage"
                        required property var modelData
                        required property int index
                        readonly property bool current: root.sheet && root.sheet.page === index
                        width: pageList.width
                        height: root.theme.rowCompact
                        topPadding: 0
                        bottomPadding: 0
                        leftPadding: root.theme.spacing2
                        rightPadding: root.theme.spacing2
                        Accessible.name: modelData.name
                        onClicked: root.sheet.page = index
                        contentItem: RowLayout {
                            spacing: root.theme.spacing2
                            Label {
                                Layout.fillWidth: true
                                text: pageRow.modelData.name
                                color: root.theme.foreground
                                font.weight: pageRow.current ? Font.DemiBold : Font.Normal
                                elide: Text.ElideRight
                            }
                            Label {
                                text: pageRow.modelData.detail
                                visible: text.length > 0 && pageRow.width > 190
                                color: root.theme.muted
                                font.pixelSize: root.theme.fontCaption
                                font.features: { "tnum": 1 }
                            }
                        }
                        background: Rectangle {
                            radius: root.theme.radius1
                            color: pageRow.current ? root.theme.selection : pageRow.hovered ? root.theme.accentTint : "transparent"
                        }
                    }
                }

                PanelTitle {
                    theme: root.theme
                    visible: !root.failed
                    text: qsTr("Layers")
                    detail: root.sheet && root.sheet.layers.hiddenCount > 0
                            ? qsTr("%1 hidden").arg(root.sheet.layers.hiddenCount) : root.sheet ? root.sheet.layers.count : ""
                    IconButton {
                        objectName: "showAllLayers"
                        theme: root.theme
                        glyph: "eye"
                        enabled: root.sheet && root.sheet.layers.hiddenCount > 0
                        Accessible.name: qsTr("Show all layers")
                        onClicked: root.sheet.layers.showAll()
                        ThemedToolTip { theme: root.theme; text: qsTr("Show all layers"); visible: parent.hovered }
                    }
                }
                ListView {
                    id: layerList
                    objectName: "sheetLayers"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    model: root.sheet ? root.sheet.layers : null
                    ScrollIndicator.vertical: ScrollIndicator {}
                    delegate: ItemDelegate {
                        id: layerRow
                        objectName: "sheetLayer"
                        required property int index
                        required property string name
                        required property string swatch
                        required property bool shown
                        width: layerList.width
                        height: root.theme.rowCompact
                        topPadding: 0
                        bottomPadding: 0
                        leftPadding: root.theme.spacing2
                        rightPadding: 0
                        Accessible.role: Accessible.CheckBox
                        Accessible.name: name
                        Accessible.checked: shown
                        onClicked: root.sheet.layers.setShown(index, !shown)
                        contentItem: RowLayout {
                            spacing: root.theme.spacing2
                            Rectangle {
                                implicitWidth: 10
                                implicitHeight: 10
                                radius: 2
                                color: layerRow.swatch.length > 0 ? layerRow.swatch : root.theme.foreground
                                border.color: root.theme.border
                                opacity: layerRow.shown ? 1 : 0.35
                            }
                            Label {
                                Layout.fillWidth: true
                                text: layerRow.name
                                color: layerRow.shown ? root.theme.foreground : root.theme.muted
                                elide: Text.ElideMiddle
                            }
                            ThemedToolButton {
                                objectName: "onlyLayer"
                                theme: root.theme
                                visible: layerRow.hovered && root.sheet.layers.count > 1
                                implicitHeight: 24
                                font.pixelSize: root.theme.fontCaption
                                text: qsTr("Only")
                                Accessible.name: qsTr("Show only %1").arg(layerRow.name)
                                onClicked: root.sheet.layers.showOnly(layerRow.index)
                            }
                            Item {
                                implicitWidth: 28
                                implicitHeight: 28
                                ToolIcon {
                                    anchors.centerIn: parent
                                    width: 16
                                    height: 16
                                    visible: !layerRow.shown || layerRow.hovered
                                    name: layerRow.shown ? "eye" : "hide"
                                    color: root.theme.muted
                                }
                            }
                        }
                        background: Rectangle {
                            radius: root.theme.radius1
                            color: layerRow.hovered ? root.theme.accentTint : "transparent"
                        }
                    }
                }

                // The one thing that makes every size wrong, so it is always in sight.
                RowLayout {
                    Layout.fillWidth: true
                    visible: root.sheet && root.sheet.ready
                    spacing: root.theme.spacing2
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Drawn in")
                        color: root.theme.foreground
                        elide: Text.ElideRight
                    }
                    ThemedComboBox {
                        id: unitChoice
                        objectName: "sheetUnit"
                        theme: root.theme
                        Layout.preferredWidth: 88
                        model: ["mm", "cm", "m", "in", "ft"]
                        currentIndex: root.sheet ? model.indexOf(root.sheet.unit) : 0
                        displayText: root.sheet ? root.sheet.unit : ""
                        Accessible.name: qsTr("Drawing unit")
                        onActivated: function(index) { root.sheet.unit = model[index] }
                    }
                }
                RowLayout {
                    id: scaleRow
                    // Typing what the length measured last really is.
                    property bool asking: false
                    readonly property var steps: [1, 2, 4, 5, 10, 0.5, 0.2, 0.1, 0.05, 0.02, 0.01]
                    function written(scale) {
                        const round = function(value) { return Number(value.toPrecision(5)).toString() }
                        return scale >= 1 ? qsTr("%1:1").arg(round(scale)) : qsTr("1:%1").arg(round(1 / scale))
                    }
                    readonly property bool lengthMeasured: root.measure !== null && root.measure.canPin
                                                           && (root.measure.resultUnit === "mm" || root.measure.resultUnit === "in")
                    Layout.fillWidth: true
                    visible: root.sheet && root.sheet.ready
                    spacing: root.theme.spacing2
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Scale")
                        color: root.theme.foreground
                        elide: Text.ElideRight
                    }
                    ThemedComboBox {
                        objectName: "sheetScale"
                        theme: root.theme
                        Layout.preferredWidth: 88
                        popup.width: 176
                        model: scaleRow.steps.map(scaleRow.written).concat([qsTr("From a known length")])
                        currentIndex: root.sheet ? scaleRow.steps.findIndex(step => Math.abs(step - root.sheet.scale) < 1e-6 * step) : 0
                        displayText: root.sheet ? scaleRow.written(root.sheet.scale) : ""
                        Accessible.name: qsTr("Scale this page is drawn at")
                        onActivated: function(index) {
                            scaleRow.asking = index === scaleRow.steps.length
                            if (!scaleRow.asking) root.sheet.scale = scaleRow.steps[index]
                        }
                    }
                }
                Label {
                    objectName: "sheetScaleNote"
                    Layout.fillWidth: true
                    visible: text.length > 0 && !scaleRow.asking
                    text: root.sheet ? root.sheet.scaleNote : ""
                    color: root.theme.muted
                    font.pixelSize: root.theme.fontCaption
                    wrapMode: Text.Wrap
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: scaleRow.asking && root.sheet && root.sheet.ready
                    spacing: root.theme.spacing1
                    Label {
                        Layout.fillWidth: true
                        text: scaleRow.lengthMeasured ? qsTr("%1 %2 measured. What is it really?").arg(root.measure.resultText).arg(root.measure.resultUnit)
                                                      : qsTr("Click a line or two points whose length you know.")
                        color: root.theme.muted
                        font.pixelSize: root.theme.fontCaption
                        wrapMode: Text.Wrap
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        visible: scaleRow.lengthMeasured
                        spacing: root.theme.spacing2
                        ThemedTextField {
                            id: knownLength
                            objectName: "sheetKnownLength"
                            theme: root.theme
                            Layout.fillWidth: true
                            placeholderText: root.measure ? root.measure.resultUnit : ""
                            inputMethodHints: Qt.ImhFormattedNumbersOnly
                            Accessible.name: qsTr("Its real length")
                            onAccepted: setScale.clicked()
                        }
                        ThemedButton {
                            id: setScale
                            objectName: "sheetSetScale"
                            theme: root.theme
                            text: qsTr("Set")
                            enabled: Number(knownLength.text.replace(",", ".")) > 0
                            onClicked: {
                                root.sheet.setScaleFromLength(Number(knownLength.text.replace(",", ".")))
                                knownLength.clear()
                                scaleRow.asking = false
                                view.forceActiveFocus()
                            }
                        }
                    }
                }
                Note {
                    visible: root.sheet && root.sheet.ready && !root.sheet.unitKnown
                    text: qsTr("The file does not say its unit. Check it against a size you know.")
                }
                Note {
                    visible: root.sheet && root.sheet.typedOverCount > 0
                    text: root.sheet && root.sheet.typedOverCount === 1
                          ? qsTr("1 dimension is typed over: its text is not the size drawn.")
                          : qsTr("%1 dimensions are typed over: their text is not the size drawn.").arg(root.sheet ? root.sheet.typedOverCount : 0)
                    action: qsTr("Show")
                    onTriggered: root.sheet.showNextTypedOver()
                }
                Repeater {
                    model: root.sheet ? root.sheet.notes : []
                    delegate: Note {
                        required property string modelData
                        text: modelData
                    }
                }
            }
        }

        ElevatedPanel {
            id: viewport
            theme: root.theme
            wellSurface: true
            Layout.fillWidth: true
            Layout.fillHeight: true

            SheetView {
                id: view
                objectName: "sheetView"
                anchors.fill: parent
                sheet: root.sheet
                paper: root.theme.viewport
                ink: root.theme.foreground
                accent: root.theme.accent
                measureColor: root.theme.measureColor("amber")
                pinColors: {
                    const colors = {}
                    for (const key of root.theme.measureColorKeys) colors[key] = root.theme.measureColor(key)
                    return colors
                }
                focus: true
                Accessible.name: qsTr("Drawing")
                onPageStepRequested: function(by) { root.stepPage(by) }
                PinchHandler {
                    target: null
                    acceptedDevices: PointerDevice.TouchScreen
                    onScaleChanged: function(delta) { view.zoomAt(centroid.position, delta) }
                    onTranslationChanged: function(delta) { view.panBy(Qt.point(delta.x, delta.y)) }
                }

                HoverHandler { id: pointerOverView }

                // What a click would take, marked and named as on a model.
                MeasurementOverlay {
                    objectName: "sheetOverlay"
                    anchors.fill: parent
                    theme: root.theme
                    view: flatProjection
                    revision: view.revision
                    visualTheme: QtObject { readonly property color markerBorder: root.theme.viewport }
                    hover: root.editing ? (root.edit.hover.kind !== undefined ? ({ info: root.edit.hover }) : null)
                         : root.measure && root.measure.hover.kind !== undefined ? ({ info: root.measure.hover }) : null
                    pointer: pointerOverView.point.position
                    showHover: pointerOverView.hovered
                }
                QtObject {
                    id: flatProjection
                    readonly property var camera: null
                    function mapFrom3DScene(point) { return view.toScreen(point.x, point.y) }
                }

                // Measurements kept in the view.
                Repeater {
                    model: root.measure && !root.editing ? root.measure.pinnedResults : []
                    delegate: SheetTag {
                        theme: root.theme
                        required property var modelData
                        objectName: "sheetPin"
                        color: root.theme.measureColor(modelData.color)
                        text: modelData.title + "  " + modelData.text
                        at: view.revision >= 0 ? view.toScreen(modelData.point.x, modelData.point.y) : Qt.point(0, 0)
                        offset: modelData.offset
                        draggable: true
                        onMoved: function(x, y) { root.measure.setPinOffset(modelData.id, x, y) }
                    }
                }
                // The picks, numbered as in the panel.
                Repeater {
                    model: root.measure && !root.measure.multiPick && root.measure.pickedEntities.length > 1 ? root.measure.pickedEntities : []
                    delegate: Rectangle {
                        required property var modelData
                        required property int index
                        readonly property point at: view.revision >= 0 ? view.toScreen(modelData.point.x, modelData.point.y) : Qt.point(0, 0)
                        objectName: "sheetPick"
                        x: Math.round(at.x) - 9
                        y: Math.round(at.y) - 9
                        width: 18
                        height: 18
                        radius: 9
                        color: root.theme.measureColor("amber")
                        border.color: root.theme.surface3
                        Label {
                            anchors.centerIn: parent
                            text: parent.index + 1
                            color: root.theme.surface3
                            font.pixelSize: root.theme.fontCaption
                            font.weight: Font.Bold
                        }
                    }
                }
                // The value, where it was measured.
                SheetTag {
                    theme: root.theme
                    objectName: "sheetTag"
                    color: root.theme.measureColor("amber")
                    text: root.measure && root.measure.canPin ? root.measure.resultText + (root.measure.resultUnit === "°" ? "" : " ") + root.measure.resultUnit : ""
                    at: view.markPosition
                }

                // Text as it is typed: where and as large as it will be.
                Rectangle {
                    id: typingBox
                    readonly property var note: root.edit && root.typing ? root.edit.typing : null
                    readonly property point at: note && view.revision >= 0 ? view.toScreen(note.x, note.y) : Qt.point(0, 0)
                    visible: note !== null
                    x: words.x - 5
                    y: words.y - 3
                    width: words.width + 10
                    height: words.height + 6
                    radius: root.theme.radius1
                    color: root.theme.viewport
                    border.color: root.theme.accent
                }
                TextEdit {
                    id: words
                    objectName: "sheetWords"
                    visible: typingBox.visible
                    readonly property real capHeight: typingBox.note ? typingBox.note.height * view.pixelsPerUnit : 0
                    // Readable while it is typed, however small it is on the page.
                    font.pixelSize: Math.max(12, Math.min(400, typingBox.note ? Math.round(typingBox.note.em * view.pixelsPerUnit) : 12))
                    x: Math.round(typingBox.note && typingBox.note.left ? typingBox.at.x - width : typingBox.at.x)
                    y: Math.round(typingBox.at.y + capHeight - baselineOffset)
                    width: Math.max(placeholder.visible ? placeholder.implicitWidth : 8, contentWidth) + 2
                    color: typingBox.note && typingBox.note.color !== "ink" ? typingBox.note.color : root.theme.foreground
                    selectionColor: root.theme.selection
                    selectedTextColor: root.theme.foreground
                    selectByMouse: true
                    textFormat: TextEdit.PlainText
                    Accessible.name: qsTr("Text")
                    onVisibleChanged: {
                        if (!visible) return
                        text = typingBox.note.text
                        forceActiveFocus()
                        selectAll()
                    }
                    onTextChanged: if (visible) root.edit.typed(text)
                    Keys.onPressed: function(event) {
                        if (event.key === Qt.Key_Escape) root.edit.cancelTyping()
                        else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && !(event.modifiers & Qt.ShiftModifier)) root.edit.finishTyping(text)
                        else return
                        event.accepted = true
                        view.forceActiveFocus()
                    }
                    Label {
                        id: placeholder
                        visible: words.text.length === 0 && words.preeditText.length === 0
                        text: typingBox.note && typingBox.note.optional ? qsTr("Text, or Enter for none") : qsTr("Text")
                        font.pixelSize: words.font.pixelSize
                        color: root.theme.muted
                    }
                }
            }
            ViewportEdge { theme: root.theme }

            // What to do next, while something is being drawn.
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.top: parent.top
                anchors.topMargin: 10
                width: hintLabel.implicitWidth + 2 * root.theme.spacing3
                height: hintLabel.implicitHeight + 2 * root.theme.spacing1
                visible: root.editing && hintLabel.text.length > 0
                z: 2
                radius: height / 2
                color: root.theme.viewportToolbarFill
                border.color: root.theme.viewportToolbarHairline
                Label {
                    id: hintLabel
                    objectName: "sheetHint"
                    anchors.centerIn: parent
                    text: root.editing ? root.edit.hint : ""
                    color: root.theme.foreground
                }
            }

            Rectangle {
                objectName: "sheetDock"
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 10
                width: dockColumn.implicitWidth + 2 * 6
                height: dockColumn.implicitHeight + 2 * 5
                visible: root.sheet && root.sheet.ready
                z: 2
                radius: 9
                color: root.theme.viewportToolbarFill
                border.color: root.theme.viewportToolbarHairline
                // What is between its buttons is not the drawing under it.
                TapHandler { gesturePolicy: TapHandler.ReleaseWithinBounds }
                HoverHandler { cursorShape: Qt.ArrowCursor }
                ColumnLayout {
                    id: dockColumn
                    anchors.centerIn: parent
                    spacing: 5

                    // How what is added looks.
                    RowLayout {
                        objectName: "sheetStyle"
                        Layout.alignment: Qt.AlignHCenter
                        visible: root.editing && (root.edit.tool !== "select" || root.edit.selectedCount > 0)
                        spacing: root.theme.spacing1
                        Repeater {
                            model: root.edit ? root.edit.colors : []
                            delegate: StyleButton {
                                required property string modelData
                                required property int index
                                objectName: "sheetColor"
                                readonly property string colorName: [qsTr("Ink"), qsTr("Red"), qsTr("Orange"), qsTr("Green"), qsTr("Blue"), qsTr("Purple"), qsTr("Gray")][index]
                                implicitWidth: 26
                                lit: root.edit.color === modelData
                                hint: colorName
                                onClicked: root.edit.color = modelData
                                Rectangle {
                                    anchors.centerIn: parent
                                    width: 14
                                    height: 14
                                    radius: 7
                                    color: modelData === "ink" ? root.theme.foreground : modelData
                                }
                            }
                        }
                        StyleGap {}
                        Repeater {
                            model: [{ weight: 0.18, name: qsTr("Thin line, 0.18 mm") }, { weight: 0.35, name: qsTr("Medium line, 0.35 mm") }, { weight: 0.7, name: qsTr("Thick line, 0.7 mm") }]
                            delegate: StyleButton {
                                required property var modelData
                                required property int index
                                objectName: "sheetWeight"
                                lit: Math.abs(root.edit.weight - modelData.weight) < 0.01
                                hint: modelData.name
                                onClicked: root.edit.weight = modelData.weight
                                Rectangle { anchors.centerIn: parent; width: 18; height: [1, 2, 4][index]; radius: height / 2; color: root.theme.foreground }
                            }
                        }
                        StyleGap {}
                        Repeater {
                            model: [false, true]
                            delegate: StyleButton {
                                required property bool modelData
                                objectName: "sheetDashed"
                                lit: root.edit.dashed === modelData
                                hint: modelData ? qsTr("Dashed line") : qsTr("Solid line")
                                onClicked: root.edit.dashed = modelData
                                Row {
                                    anchors.centerIn: parent
                                    spacing: modelData ? 3 : 0
                                    Repeater {
                                        model: modelData ? 3 : 1
                                        Rectangle { width: modelData ? 5 : 20; height: 2; radius: 1; color: root.theme.foreground }
                                    }
                                }
                            }
                        }
                        StyleGap {}
                        Repeater {
                            model: [{ key: "s", px: 11, name: qsTr("Small text") }, { key: "m", px: 14, name: qsTr("Medium text, like the drawing's own") }, { key: "l", px: 18, name: qsTr("Large text") }]
                            delegate: StyleButton {
                                required property var modelData
                                objectName: "sheetSize"
                                lit: root.edit.size === modelData.key
                                hint: modelData.name
                                onClicked: root.edit.size = modelData.key
                                Label { anchors.centerIn: parent; text: "A"; font.pixelSize: modelData.px; font.weight: Font.Medium; color: root.theme.foreground }
                            }
                        }
                    }
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: 1
                        visible: root.editing && (root.edit.tool !== "select" || root.edit.selectedCount > 0)
                        color: root.theme.viewportToolbarHairline
                    }

                    RowLayout {
                        Layout.alignment: Qt.AlignHCenter
                        visible: !root.editing
                        spacing: 1
                        DockButton {
                            objectName: "sheetFit"
                            glyph: "toolbarFit"
                            text: qsTr("Fit")
                            hint: qsTr("Show the whole page (F)")
                            onClicked: view.fit()
                        }
                        DockButton {
                            objectName: "sheetMeasure"
                            glyph: "toolbarMeasure"
                            text: qsTr("Measure")
                            lit: root.measuring
                            onClicked: if (root.measuring) root.stopMeasuring(); else { root.sending = ""; root.measuring = true }
                        }
                        DockButton {
                            objectName: "sheetEdit"
                            glyph: "toolbarEdit"
                            text: qsTr("Edit")
                            hint: qsTr("Remove things, add dimensions, text and shapes")
                            onClicked: root.startEditing()
                        }
                        DockButton {
                            objectName: "sheetCapture"
                            glyph: "toolbarCapture"
                            text: qsTr("Capture")
                            hint: qsTr("A picture on a transparent background")
                            lit: root.sending === "capture"
                            onClicked: root.send("capture")
                        }
                        Label {
                            Layout.preferredWidth: 52
                            horizontalAlignment: Text.AlignHCenter
                            text: qsTr("%1%").arg(Math.round(view.zoom * 100))
                            color: root.theme.muted
                            font.features: { "tnum": 1 }
                        }
                    }
                    RowLayout {
                        Layout.alignment: Qt.AlignHCenter
                        visible: root.editing
                        spacing: 1
                        Repeater {
                            model: [{ key: "select", glyph: "editSelect", name: qsTr("Select") }, { key: "dimension", glyph: "editDimension", name: qsTr("Dimension") },
                                    { key: "text", glyph: "editText", name: qsTr("Text") }, { key: "arrow", glyph: "editArrow", name: qsTr("Arrow") },
                                    { key: "line", glyph: "editLine", name: qsTr("Line") }, { key: "rectangle", glyph: "editRectangle", name: qsTr("Rectangle") },
                                    { key: "circle", glyph: "editCircle", name: qsTr("Circle") }]
                            delegate: DockButton {
                                required property var modelData
                                objectName: "sheetTool-" + modelData.key
                                glyph: modelData.glyph
                                text: modelData.name
                                lit: root.editing && root.edit.tool === modelData.key
                                onClicked: root.pickTool(modelData.key)
                            }
                        }
                        StyleGap {}
                        DockButton {
                            objectName: "sheetRemove"
                            glyph: "editRemove"
                            text: qsTr("Delete")
                            hint: qsTr("Remove the selection (Delete)")
                            enabled: root.edit !== null && root.edit.selectedCount > 0
                            onClicked: root.edit.removeSelection()
                        }
                        DockButton {
                            objectName: "sheetUndo"
                            glyph: "editUndo"
                            text: qsTr("Undo")
                            enabled: root.edit !== null && root.edit.canUndo
                            onClicked: root.edit.undo()
                        }
                        DockButton {
                            objectName: "sheetRedo"
                            glyph: "editRedo"
                            text: qsTr("Redo")
                            enabled: root.edit !== null && root.edit.canRedo
                            onClicked: root.edit.redo()
                        }
                        DockButton {
                            objectName: "sheetOriginal"
                            glyph: "editOriginal"
                            text: qsTr("Original")
                            hint: qsTr("Show the file as it was opened")
                            lit: root.edit !== null && root.edit.showOriginal
                            enabled: root.edit !== null && root.edit.edited
                            onClicked: root.edit.showOriginal = !root.edit.showOriginal
                        }
                        DockButton {
                            objectName: "sheetDone"
                            glyph: "editDone"
                            text: qsTr("Done")
                            onClicked: { root.edit.active = false; view.forceActiveFocus() }
                        }
                    }
                }
            }

            // How saving or copying went.
            Rectangle {
                id: notice
                objectName: "sheetNotice"
                property string text
                property bool failed: false
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: root.theme.spacing3
                width: Math.min(320, noticeRow.implicitWidth + 2 * root.theme.spacing3)
                height: noticeRow.implicitHeight + 2 * root.theme.spacing2
                visible: text.length > 0
                z: 30
                radius: root.theme.radius3
                color: root.theme.surface3
                border.color: root.theme.border
                RowLayout {
                    id: noticeRow
                    anchors.fill: parent
                    anchors.leftMargin: root.theme.spacing3
                    anchors.rightMargin: root.theme.spacing2
                    spacing: root.theme.spacing2
                    ToolIcon { implicitWidth: 18; implicitHeight: 18; name: notice.failed ? "alert" : "check"; color: notice.failed ? root.theme.error : root.theme.success }
                    Label { Layout.fillWidth: true; text: notice.text; color: root.theme.foreground; wrapMode: Text.Wrap }
                    IconButton { theme: root.theme; glyph: "close"; Accessible.name: qsTr("Dismiss"); onClicked: notice.text = "" }
                }
                Timer { id: noticeTimer; interval: 5000; onTriggered: notice.text = "" }
            }

            FloatingToolWindow {
                objectName: "sheetSendWindow"
                theme: root.theme
                shown: root.sending.length > 0 && root.sheet !== null && root.sheet.ready
                title: root.sending === "pdf" ? qsTr("Export as PDF") : qsTr("Capture")
                defaultRightMargin: root.theme.spacing3
                defaultBottomMargin: viewport.height - height - root.theme.spacing3
                onCloseRequested: root.sending = ""
                Item {
                    anchors.fill: parent
                    implicitWidth: 264
                    implicitHeight: (root.sending === "pdf" ? pdfPanel.implicitHeight : capturePanel.implicitHeight) + 2 * root.theme.spacing3
                    ColumnLayout {
                        id: capturePanel
                        property string lines: "black"
                        property bool viewOnly: true
                        visible: root.sending !== "pdf"
                        anchors { left: parent.left; right: parent.right; top: parent.top; margins: root.theme.spacing3 }
                        spacing: root.theme.spacing2
                        Label { text: qsTr("Lines"); color: root.theme.muted; font.pixelSize: root.theme.fontCaption }
                        ThemedSegmentedControl {
                            objectName: "captureLines"
                            theme: root.theme
                            Layout.fillWidth: true
                            readonly property var keys: ["black", "white", "color"]
                            model: [qsTr("Black"), qsTr("White"), qsTr("Color")]
                            currentIndex: keys.indexOf(capturePanel.lines)
                            onActivated: function(index) { capturePanel.lines = keys[index] }
                        }
                        Label { text: qsTr("Area"); color: root.theme.muted; font.pixelSize: root.theme.fontCaption }
                        ThemedSegmentedControl {
                            objectName: "captureArea"
                            theme: root.theme
                            Layout.fillWidth: true
                            model: [qsTr("This view"), qsTr("Whole page")]
                            currentIndex: capturePanel.viewOnly ? 0 : 1
                            onActivated: function(index) { capturePanel.viewOnly = index === 0 }
                        }
                        Label {
                            Layout.fillWidth: true
                            text: qsTr("The background is transparent.")
                            color: root.theme.muted
                            font.pixelSize: root.theme.fontCaption
                            wrapMode: Text.Wrap
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: root.theme.spacing2
                            ThemedButton { objectName: "captureCopy"; theme: root.theme; Layout.fillWidth: true; text: qsTr("Copy"); onClicked: root.takePicture("") }
                            ThemedButton { theme: root.theme; Layout.fillWidth: true; text: qsTr("Save PNG…"); enabled: root.sheet !== null && !root.sheet.exporting; onClicked: root.savePicture() }
                        }
                    }
                    ColumnLayout {
                        id: pdfPanel
                        readonly property var papers: ["true", "a4", "a3", "letter", "tabloid"]
                        property string paper: "true"
                        property bool allPages: true
                        visible: root.sending === "pdf"
                        anchors { left: parent.left; right: parent.right; top: parent.top; margins: root.theme.spacing3 }
                        spacing: root.theme.spacing2
                        Label { text: qsTr("Size"); color: root.theme.muted; font.pixelSize: root.theme.fontCaption }
                        ThemedComboBox {
                            objectName: "pdfPaper"
                            theme: root.theme
                            Layout.fillWidth: true
                            model: [qsTr("True size, 1:1"), qsTr("Fit to A4"), qsTr("Fit to A3"), qsTr("Fit to Letter"), qsTr("Fit to Tabloid")]
                            currentIndex: pdfPanel.papers.indexOf(pdfPanel.paper)
                            Accessible.name: qsTr("Size")
                            onActivated: function(index) { pdfPanel.paper = pdfPanel.papers[index] }
                        }
                        Label { visible: root.pages.length > 1; text: qsTr("Pages"); color: root.theme.muted; font.pixelSize: root.theme.fontCaption }
                        ThemedSegmentedControl {
                            visible: root.pages.length > 1
                            theme: root.theme
                            Layout.fillWidth: true
                            model: [qsTr("All %1").arg(root.pages.length), qsTr("This page")]
                            currentIndex: pdfPanel.allPages ? 0 : 1
                            onActivated: function(index) { pdfPanel.allPages = index === 0 }
                        }
                        ThemedButton {
                            objectName: "pdfExport"
                            theme: root.theme
                            Layout.fillWidth: true
                            text: root.sheet && root.sheet.exporting ? qsTr("Exporting…") : qsTr("Export…")
                            enabled: root.sheet !== null && !root.sheet.exporting
                            onClicked: saveDialog.ask("pdf")
                        }
                    }
                }
            }

            FloatingToolWindow {
                objectName: "sheetMeasureWindow"
                theme: root.theme
                shown: root.measuring && root.sheet !== null && root.sheet.ready
                title: qsTr("Measure")
                defaultRightMargin: root.theme.spacing3
                defaultBottomMargin: viewport.height - height - root.theme.spacing3
                onCloseRequested: root.stopMeasuring()
                MeasurementPanel {
                    anchors.fill: parent
                    theme: root.theme
                    embedded: true
                    flat: true
                    taskController: root.measure
                }
            }

            Column {
                anchors.centerIn: parent
                width: Math.min(viewport.width - 48, 460)
                spacing: root.theme.spacing2
                visible: root.failed || openingDelay.shown
                Label {
                    width: parent.width
                    text: root.failed ? qsTr("File could not be opened") : qsTr("Opening…")
                    color: root.failed ? root.theme.error : root.theme.foreground
                    horizontalAlignment: Text.AlignHCenter
                }
                Label {
                    objectName: "sheetError"
                    width: parent.width
                    visible: root.failed
                    text: root.controller ? root.controller.errorMessage : ""
                    color: root.theme.muted
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }
            }
            // Most files are there before a word about opening them could be read.
            Timer {
                id: openingDelay
                property bool shown: false
                readonly property bool waiting: root.sheet !== null && root.sheet.loading
                interval: 400
                onWaitingChanged: { shown = false; if (waiting) restart(); else stop() }
                onTriggered: shown = true
            }
        }
    }

    PanelSplitter {
        id: sideSplitter
        objectName: "sheetSplitter"
        theme: root.theme
        preferences: root.preferences
        key: "inspectTree"
        panel: sidePanel
        gap: workspaceRow.spacing
        defaultWidth: 248
        minimumWidth: 180
        maximumWidth: Math.min(640, root.width - 3 * root.theme.spacing3 - 320)
    }

    // A tool of the bar at the foot of the drawing: its symbol over its name, as on a model.
    component DockButton: ThemedToolButton {
        id: tool
        property string glyph
        property string hint: ""
        property bool lit: false
        // Symbols alone where the names would not fit.
        readonly property bool bare: viewport.width < 740 && root.editing
        theme: root.theme
        checked: lit
        focusPolicy: Qt.TabFocus
        checkedFill: root.theme.viewportToolbarActive
        implicitWidth: bare ? 32 : Math.max(52, toolName.implicitWidth + 12)
        implicitHeight: 42
        padding: 4
        Accessible.name: text
        contentItem: Item {
            opacity: tool.enabled ? 1 : 0.45
            Column {
                anchors.centerIn: parent
                spacing: 3
                ToolIcon {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: 17
                    height: 17
                    strokeWidth: 1.6 * 17 / 24
                    name: tool.glyph
                    color: tool.lit ? root.theme.accent : tool.subduedForeground
                }
                Label {
                    id: toolName
                    visible: !tool.bare
                    text: tool.text
                    color: tool.lit ? tool.foreground : tool.subduedForeground
                    font.pixelSize: root.theme.fontCaption
                }
            }
        }
        ThemedToolTip { theme: root.theme; text: tool.hint.length > 0 ? tool.hint : tool.text; visible: tool.hovered && (tool.hint.length > 0 || tool.bare) }
    }

    // One choice of how added things look.
    component StyleButton: ThemedToolButton {
        property bool lit: false
        property string hint: ""
        theme: root.theme
        checked: lit
        // The text being typed keeps the keyboard.
        focusPolicy: Qt.TabFocus
        checkedFill: root.theme.viewportToolbarActive
        implicitWidth: 30
        implicitHeight: 26
        padding: 0
        Accessible.name: hint
        contentItem: null
        ThemedToolTip { theme: root.theme; text: parent.hint; visible: parent.hovered && parent.hint.length > 0 }
    }
    component StyleGap: Rectangle {
        Layout.leftMargin: 4
        Layout.rightMargin: 4
        implicitWidth: 1
        implicitHeight: 18
        color: root.theme.viewportToolbarHairline
    }

    component Note: RowLayout {
        id: note
        property string text
        property string action: ""
        signal triggered()
        Layout.fillWidth: true
        spacing: root.theme.spacing2
        ToolIcon {
            Layout.alignment: Qt.AlignTop
            implicitWidth: 16
            implicitHeight: 16
            name: "alert"
            color: root.theme.warning
        }
        Label {
            Layout.fillWidth: true
            text: note.text
            color: root.theme.foreground
            font.pixelSize: root.theme.fontCaption
            wrapMode: Text.Wrap
        }
        ThemedButton {
            theme: root.theme
            visible: note.action.length > 0
            text: note.action
            onClicked: note.triggered()
        }
    }
}
