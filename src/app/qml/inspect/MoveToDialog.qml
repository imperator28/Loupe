import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Move to…: the sub-assemblies the selected components can go into, as the tree has them.
Dialog {
    id: root

    objectName: "moveToDialog"
    property QtObject theme
    property var editor: null
    property var nodeIds: []
    property var targets: []

    function choose(ids) {
        nodeIds = ids
        targets = editor ? editor.moveTargets(ids) : []
        open()
    }
    function take(target) {
        if (!target || target.current) return
        close()
        editor.moveInto(nodeIds, target.nodeId)
    }

    modal: true
    dim: false
    anchors.centerIn: Overlay.overlay
    width: 380
    padding: 20
    header: null
    footer: null
    background: Rectangle {
        radius: root.theme.radius4
        color: root.theme.surface3
        border.color: root.theme.border
    }

    contentItem: ColumnLayout {
        spacing: 12
        Label {
            Layout.fillWidth: true
            text: root.nodeIds.length === 1 && root.editor ? qsTr("Move %1 to").arg(root.editor.displayName(root.nodeIds[0]))
                                                          : qsTr("Move %1 components to").arg(root.nodeIds.length)
            font.bold: true
            font.pixelSize: root.theme.fontTitle
            color: root.theme.foreground
            elide: Text.ElideRight
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(320, Math.max(root.theme.rowCompact, targetList.contentHeight) + 2)
            radius: root.theme.radius2
            color: root.theme.surfaceRaised
            border.color: root.theme.border
            ListView {
                id: targetList
                objectName: "moveToTargets"
                anchors.fill: parent
                anchors.margins: 1
                clip: true
                model: root.targets
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: targetList.contentHeight > targetList.height ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }
                delegate: ItemDelegate {
                    id: targetRow
                    required property var modelData
                    width: targetList.width
                    height: root.theme.rowCompact
                    enabled: !modelData.current
                    leftPadding: 10 + Math.min(modelData.depth, 10) * 14
                    background: Rectangle {
                        color: targetRow.hovered || targetRow.visualFocus ? root.theme.accentTint : "transparent"
                    }
                    contentItem: Label {
                        text: targetRow.modelData.current ? qsTr("%1  (there now)").arg(targetRow.modelData.name) : targetRow.modelData.name
                        color: targetRow.enabled ? root.theme.foreground : root.theme.muted
                        elide: Text.ElideRight
                        verticalAlignment: Text.AlignVCenter
                    }
                    onClicked: root.take(modelData)
                }
            }
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: root.theme.muted
            font.pixelSize: root.theme.fontCaption
            text: qsTr("Nothing moves in space: only its place in the tree changes.")
        }
        RowLayout {
            Layout.fillWidth: true
            Item { Layout.fillWidth: true }
            ThemedButton { theme: root.theme; text: qsTr("Cancel"); onClicked: root.close() }
        }
    }
}
