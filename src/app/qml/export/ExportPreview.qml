import QtQuick
import QtQuick.Controls
import "../inspect" as Inspect

Inspect.ElevatedPanel {
    id: root

    property QtObject controller
    property string title
    property string emptyText
    property string displayOnlyNodeId
    property string highlightNodeId
    property bool requireSelection: false
    property bool selectionEnabled: false
    property bool loadEnabled: true
    readonly property bool viewportReady: viewportLoader.status === Loader.Ready

    // Assigned rather than bound, because the viewport's own render-mode combo assigns too;
    // a binding here would be destroyed the first time the combo was used.
    function setRenderMode(mode) {
        if (viewportLoader.item) viewportLoader.item.renderMode = mode
    }

    // Safe to call before the asynchronous Loader has produced the viewport --
    // onLoaded requests the fit itself in that case.
    function requestFit() {
        if (viewportLoader.item) viewportLoader.item.requestFit()
    }

    wellSurface: true

    Loader {
        id: viewportLoader
        anchors.fill: parent
        // To the panel's very edge; ViewportEdge rounds it off.
        clip: true
        active: root.loadEnabled && root.controller
        asynchronous: true
        source: "../inspect/StepViewport.qml"
        onLoaded: {
            item.controller = root.controller
            item.theme = Qt.binding(function() { return root.theme })
            item.presentationOnly = true
            item.renderModeControlVisible = true
            // Both Export previews are orbitable, so both get the view cube -- once there is
            // something to orbit: over the empty preview it sat on top of the hint.
            item.viewCubeVisible = Qt.binding(function() {
                return !root.requireSelection || root.displayOnlyNodeId.length > 0
            })
            item.selectionEnabled = Qt.binding(function() { return root.selectionEnabled })
            item.componentHoverEnabled = false
            item.contextActionsEnabled = true
            item.requireDisplayFilter = root.requireSelection
            item.displayOnlyNodeId = Qt.binding(function() { return root.displayOnlyNodeId })
            item.externalHighlightNodeId = Qt.binding(function() { return root.highlightNodeId })
            item.requestFit()
        }
    }

    Inspect.ViewportEdge { theme: root.theme; visible: root.viewportReady }

    Label {
        id: previewTitle
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.margins: root.theme ? root.theme.spacing3 : 12
        // Beside the display-style menu, level with it, on two lines if it needs them.
        width: (viewportLoader.item ? viewportLoader.item.renderModeControlX : parent.width) - x - (root.theme ? root.theme.spacing2 : 8)
        height: Math.max(implicitHeight, viewportLoader.item ? viewportLoader.item.renderModeControlHeight : 0)
        verticalAlignment: Text.AlignVCenter
        wrapMode: Text.Wrap
        maximumLineCount: 2
        elide: Text.ElideRight
        text: root.title
        color: root.theme ? root.theme.foreground : "transparent"
        font.bold: true
        z: 3
    }

    Label {
        anchors.centerIn: parent
        visible: root.displayOnlyNodeId.length === 0 && root.emptyText.length > 0
        text: root.emptyText
        color: root.theme ? root.theme.muted : "transparent"
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        width: Math.min(parent.width - 32, 260)
        z: 3
    }
}
