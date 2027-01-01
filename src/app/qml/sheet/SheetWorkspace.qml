import QtQuick
import QtQuick.Controls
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
    readonly property var result: sheet ? sheet.result : ({})
    readonly property bool failed: controller && !sheet.loading && !sheet.ready && controller.errorMessage.length > 0

    // The keys work from the start, without a click on the drawing first.
    readonly property bool inUse: visible && sheet !== null && sheet.ready
    onInUseChanged: if (inUse) view.forceActiveFocus()
    Component.onCompleted: if (inUse) view.forceActiveFocus()

    // Wherever the focus is; nothing here takes typing.
    Shortcut { sequence: "F"; enabled: root.inUse; onActivated: view.fit() }
    Shortcut { sequence: "PgUp"; enabled: root.inUse; onActivated: root.stepPage(-1) }
    Shortcut { sequence: "PgDown"; enabled: root.inUse; onActivated: root.stepPage(1) }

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
                focus: true
                Accessible.name: qsTr("Drawing")
                onPageStepRequested: function(by) { root.stepPage(by) }
                PinchHandler {
                    target: null
                    acceptedDevices: PointerDevice.TouchScreen
                    onScaleChanged: function(delta) { view.zoomAt(centroid.position, delta) }
                    onTranslationChanged: function(delta) { view.panBy(Qt.point(delta.x, delta.y)) }
                }

                // The value, where it was measured.
                Rectangle {
                    id: tag
                    objectName: "sheetTag"
                    readonly property string value: root.result.value !== undefined && root.result.title !== qsTr("Text") ? root.result.value : ""
                    readonly property point at: view.markPosition
                    visible: value.length > 0 && at.x > 0 && at.y > 0 && at.x < view.width && at.y < view.height
                    x: Math.round(Math.max(8, Math.min(view.width - width - 8, at.x + 12)))
                    y: Math.round(Math.max(8, Math.min(view.height - height - 8, at.y - height - 10)))
                    width: tagLabel.implicitWidth + 2 * root.theme.spacing2
                    height: tagLabel.implicitHeight + root.theme.spacing1 * 2
                    radius: root.theme.radius1
                    color: root.theme.surface3
                    border.color: root.theme.measureColor("amber")
                    Label {
                        id: tagLabel
                        anchors.centerIn: parent
                        text: tag.value
                        color: root.theme.foreground
                        font.weight: Font.DemiBold
                        font.features: { "tnum": 1 }
                    }
                }
            }
            ViewportEdge { theme: root.theme }

            // All of what was measured.
            Rectangle {
                id: resultCard
                objectName: "sheetResult"
                readonly property bool open: root.result.title !== undefined
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: root.theme.spacing3
                width: Math.min(248, viewport.width - 2 * root.theme.spacing3)
                height: resultColumn.implicitHeight + 2 * root.theme.spacing3
                visible: open
                z: 2
                radius: root.theme.radius3
                color: root.theme.viewportToolbarFill
                border.color: root.theme.viewportToolbarHairline
                // Presses on the card stay on it.
                TapHandler {}
                HoverHandler { cursorShape: Qt.ArrowCursor }
                ColumnLayout {
                    id: resultColumn
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: root.theme.spacing3
                    spacing: root.theme.spacing1
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Label {
                            Layout.fillWidth: true
                            text: root.result.title !== undefined ? root.result.title : ""
                            color: root.theme.muted
                            elide: Text.ElideRight
                        }
                        IconButton {
                            theme: root.theme
                            visible: root.result.value !== undefined && root.result.value.length > 0
                            glyph: "copy"
                            Accessible.name: qsTr("Copy")
                            onClicked: { copier.text = root.result.value; copier.selectAll(); copier.copy() }
                            ThemedToolTip { theme: root.theme; text: qsTr("Copy"); visible: parent.hovered }
                            TextEdit { id: copier; visible: false }
                        }
                        IconButton {
                            objectName: "clearMeasurement"
                            theme: root.theme
                            glyph: "close"
                            Accessible.name: qsTr("Clear")
                            onClicked: root.sheet.clearMeasurement()
                            ThemedToolTip { theme: root.theme; text: qsTr("Clear (Esc)"); visible: parent.hovered }
                        }
                    }
                    Label {
                        objectName: "sheetResultValue"
                        Layout.fillWidth: true
                        visible: text.length > 0
                        text: root.result.value !== undefined ? root.result.value : ""
                        color: root.theme.foreground
                        font.pixelSize: root.theme.fontTitle
                        font.weight: Font.DemiBold
                        font.features: { "tnum": 1 }
                        wrapMode: Text.Wrap
                        maximumLineCount: 8
                        elide: Text.ElideRight
                    }
                    Repeater {
                        model: root.result.details !== undefined ? root.result.details : []
                        delegate: RowLayout {
                            required property var modelData
                            Layout.fillWidth: true
                            Label {
                                Layout.fillWidth: true
                                text: modelData.label
                                color: root.theme.muted
                                elide: Text.ElideRight
                            }
                            Label {
                                text: modelData.value
                                color: root.theme.foreground
                                font.features: { "tnum": 1 }
                            }
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: text.length > 0
                        text: root.result.hint !== undefined ? root.result.hint : ""
                        color: root.theme.muted
                        font.pixelSize: root.theme.fontCaption
                        wrapMode: Text.Wrap
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: text.length > 0
                        text: root.result.warning !== undefined ? root.result.warning : ""
                        color: root.theme.warning
                        font.pixelSize: root.theme.fontCaption
                        wrapMode: Text.Wrap
                    }
                }
            }

            Rectangle {
                objectName: "sheetDock"
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 10
                width: dockRow.implicitWidth + 2 * 6
                height: dockRow.implicitHeight + 2 * 5
                visible: root.sheet && root.sheet.ready
                z: 2
                radius: 9
                color: root.theme.viewportToolbarFill
                border.color: root.theme.viewportToolbarHairline
                RowLayout {
                    id: dockRow
                    anchors.centerIn: parent
                    spacing: 1
                    IconButton {
                        objectName: "sheetFit"
                        theme: root.theme
                        glyph: "toolbarFit"
                        iconSize: 18
                        implicitWidth: 34
                        implicitHeight: 34
                        Accessible.name: qsTr("Fit")
                        onClicked: view.fit()
                        ThemedToolTip { theme: root.theme; text: qsTr("Show the whole page (F)"); visible: parent.hovered }
                    }
                    Label {
                        Layout.preferredWidth: 52
                        horizontalAlignment: Text.AlignHCenter
                        text: qsTr("%1%").arg(Math.round(view.zoom * 100))
                        color: root.theme.muted
                        font.features: { "tnum": 1 }
                    }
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
