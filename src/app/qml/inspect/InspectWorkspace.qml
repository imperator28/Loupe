import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import Loupe.App

Item {
    id: root
    objectName: "inspectWorkspace"
    property QtObject controller
    property QtObject theme
    // Remembers the tree panel's width; optional, so tests can load this without one.
    property QtObject preferences: null
    readonly property color foreground: theme ? theme.foreground : "transparent"
    readonly property color subduedForeground: theme ? theme.muted : "transparent"
    property string activeTask: ""
    property bool taskPanelVisible: false
    property string treeHoveredNodeId: ""
    // The row a Shift-click range runs from: the last row clicked without Shift. Kept as the
    // node, not the row number, which changes as branches open and close.
    property string treeSelectionAnchor: ""

    // A click on a tree row, the way file lists take one: alone it selects the row;
    // ⌘ (Ctrl on Windows and Linux) adds or removes it; Shift selects every row shown from
    // the anchor to it, and with ⌘ adds those rows to the selection.
    function treeClicked(row, stableId, modifiers) {
        commitRename()
        const toggle = (modifiers & Qt.ControlModifier) || (modifiers & Qt.MetaModifier)
        const range = modifiers & Qt.ShiftModifier
        const model = root.controller ? root.controller.assemblyTree : null
        // No anchor clicked in the tree yet: the part selected in the view.
        const anchor = treeSelectionAnchor.length > 0 ? treeSelectionAnchor
                     : root.controller ? root.controller.activeNodeId : ""
        const anchorRow = range && model && anchor.length > 0
            ? assemblyTree.rowAtIndex(model.indexForStableId(anchor)) : -1
        if (range && anchorRow >= 0) {
            const ids = []
            const step = row >= anchorRow ? 1 : -1
            for (let r = anchorRow; ; r += step) {
                const id = model.stableIdAt(assemblyTree.index(r, 0))
                if (id.length > 0) ids.push(id)
                if (r === row) break
            }
            root.controller.selectNodes(ids, stableId, toggle)
            return
        }
        root.controller.selectNode(stableId, toggle || range)
        treeSelectionAnchor = stableId
    }
    signal openFileRequested()

    // Names and structure (#46, #47): the edits, and what the tree shows while they are made.
    readonly property var editor: controller && controller.assemblyEditor ? controller.assemblyEditor : null
    readonly property int editRevision: editor ? editor.revision : 0
    // The row whose name is being typed, the text so far, and whether only that copy is meant.
    property string renamingNodeId: ""
    property string renameText: ""
    property bool renameOnlyThis: false
    readonly property int renameCopies: editor && editRevision >= 0 && renamingNodeId.length > 0 ? editor.copyCount(renamingNodeId) : 0
    readonly property string renameProblem: renamingNodeId.length > 0 && editor ? editor.nameError(renameText) : ""

    // What the field starts from: the part's name, or this copy's.
    function renameStart() {
        return !editor || renamingNodeId.length === 0 ? ""
             : renameOnlyThis ? editor.displayName(renamingNodeId) : editor.partName(renamingNodeId)
    }
    function beginRename(nodeId) {
        if (!editor || !editor.canRename(nodeId)) return false
        commitRename()
        const index = controller.assemblyTree.indexForStableId(nodeId)
        if (!index.valid) return false
        assemblyTree.expandToIndex(index)
        assemblyTree.positionViewAtIndex(index, TableView.Contain)
        renameOnlyThis = false
        // First: the row's field takes it as it appears.
        renameText = editor.partName(nodeId)
        renamingNodeId = nodeId
        return true
    }
    function cancelRename() { renamingNodeId = "" }
    // Enter, or leaving the field. A name that cannot be is left as it was.
    function commitRename() {
        if (renamingNodeId.length === 0) return
        const nodeId = renamingNodeId
        const text = renameText.trim()
        const same = text === renameStart()
        const refused = renameProblem.length > 0
        const only = renameOnlyThis && renameCopies > 1
        renamingNodeId = ""
        if (!same && !refused) editor.rename(nodeId, text, only)
    }

    // The nodes an action on this row is about: the selection when the row is in it.
    function nodesFor(nodeId) {
        const selected = controller ? controller.selectedNodeIds : []
        return selected.indexOf(nodeId) >= 0 ? selected : [nodeId]
    }
    function groupSelected() {
        if (!editor) return
        const made = editor.group(controller.selectedNodeIds)
        // Once the tree has its new row.
        if (made.length > 0) Qt.callLater(function() { root.beginRename(made) })
    }
    function addEmptySubassembly(parentId) {
        const made = editor ? editor.addEmptyGroup(parentId) : ""
        if (made.length > 0) Qt.callLater(function() { root.beginRename(made) })
    }

    // Dragging rows, as outline tools have it. On a sub-assembly's row: into it. Between two
    // rows: there, and where the gap could belong to several levels (below the last part of a
    // sub-assembly) moving sideways picks which: right is deeper, left further out. Straight
    // down keeps the level the row had, or the nearest there is.
    //
    // dropTarget is null where letting go would do nothing, or { side: "into", "before" or
    // "after" the row nodeId; parentId: the sub-assembly it would be in, "" for the top;
    // depth: the level; gapY: where the line goes, in the tree's content }.
    property var dragNodeIds: []
    property point dragPoint: Qt.point(0, 0)
    property point dragScenePoint: Qt.point(0, 0)
    property real dragStartX: 0
    property int dragStartDepth: 0
    property var dropTarget: null
    // Sideways travel for one level.
    readonly property int dragLevelStep: 20
    // 12 px a level for the first four, 4 px beyond: a deep branch keeps its names readable
    // instead of being indented off the panel.
    function treeIndent(depth) {
        return theme.spacing2 + Math.min(depth, 4) * 12 + Math.max(0, depth - 4) * 4
    }
    function beginRowDrag(nodeId, depth, scenePoint) {
        dragNodeIds = nodesFor(nodeId)
        dragStartX = scenePoint.x
        dragStartDepth = depth
        dragRowsTo(scenePoint)
    }
    function dropTargetAt(scenePoint) {
        const inView = assemblyTree.mapFromItem(null, scenePoint.x, scenePoint.y)
        if (inView.x < -40 || inView.y < 0 || inView.x > assemblyTree.width + 40 || inView.y > assemblyTree.height || assemblyTree.rows === 0) return null
        const at = assemblyTree.contentItem.mapFromItem(null, scenePoint.x, scenePoint.y)
        const cell = assemblyTree.cellAtPosition(assemblyTree.width / 2, at.y, true)
        // Below the last row is after it.
        let rowIndex = cell.y >= 0 ? cell.y : assemblyTree.rows - 1
        const row = assemblyTree.itemAtCell(Qt.point(0, rowIndex))
        if (!row) return null
        const part = (at.y - row.y) / Math.max(1, row.height)
        const idAt = function(index) { return controller.assemblyTree.stableIdAt(assemblyTree.index(index, 0)) }
        if (part > 0.25 && part < 0.75 && editor.isAssembly(row.stableId) && editor.canDrop(dragNodeIds, row.stableId, true))
            return { nodeId: row.stableId, side: "into", parentId: row.stableId, depth: row.depth + 1, gapY: -1 }

        // The gap above row `below`.
        const below = part < 0.5 ? rowIndex : rowIndex + 1
        const gapY = part < 0.5 ? row.y : row.y + row.height
        const hasNext = below < assemblyTree.rows
        const beside = function(id, side, depth) {
            return editor.canDrop(dragNodeIds, id, false)
                ? { nodeId: id, side: side, parentId: editor.parentOf(id), depth: depth, gapY: gapY } : null
        }
        const above = below - 1
        if (above < 0) return beside(idAt(0), "before", 0)
        const aboveDepth = assemblyTree.depth(above)
        const nextDepth = hasNext ? assemblyTree.depth(below) : 0
        // Right under an open sub-assembly's own row: before its first component.
        if (hasNext && nextDepth > aboveDepth) return beside(idAt(below), "before", nextDepth)
        // After the row above, or after any sub-assembly that ends with it.
        const wanted = Math.max(nextDepth, Math.min(aboveDepth, dragStartDepth + Math.round((scenePoint.x - dragStartX) / dragLevelStep)))
        const candidates = []
        for (let depth = aboveDepth, index = above; depth >= nextDepth; --depth) {
            while (assemblyTree.depth(index) > depth) --index
            candidates.push({ id: idAt(index), depth: depth })
        }
        candidates.sort(function(a, b) { return Math.abs(a.depth - wanted) - Math.abs(b.depth - wanted) })
        for (const candidate of candidates) {
            // Where it is already: nothing to do, rather than some other level.
            if (candidate.depth === wanted && dragNodeIds.indexOf(candidate.id) >= 0) return null
            const target = beside(candidate.id, "after", candidate.depth)
            if (target) return target
        }
        return null
    }
    function dragRowsTo(scenePoint) {
        if (dragNodeIds.length === 0) return
        dragScenePoint = Qt.point(scenePoint.x, scenePoint.y)
        dragPoint = root.mapFromItem(null, scenePoint.x, scenePoint.y)
        dropTarget = dropTargetAt(scenePoint)
    }
    function cancelRowDrag() {
        dragNodeIds = []
        dropTarget = null
    }
    // Held over a closed sub-assembly, it opens.
    readonly property string dragOpensId: dropTarget && dropTarget.side === "into" ? dropTarget.nodeId : ""
    onDragOpensIdChanged: {
        if (dragOpensId.length > 0) springOpen.restart()
        else springOpen.stop()
    }
    Timer {
        id: springOpen
        interval: 700
        onTriggered: {
            const row = assemblyTree.rowAtIndex(root.controller.assemblyTree.indexForStableId(root.dragOpensId))
            if (row < 0 || assemblyTree.isExpanded(row)) return
            assemblyTree.expand(row)
            Qt.callLater(function() { root.dragRowsTo(root.dragScenePoint) })
        }
    }
    // What letting go would do, in words.
    readonly property string dropText: {
        if (dragNodeIds.length === 0 || !editor) return ""
        if (!dropTarget) return qsTr("Drop on a sub-assembly or between rows")
        if (dropTarget.parentId.length === 0) return qsTr("To the top level")
        const name = editor.displayName(dropTarget.parentId)
        const copies = editor.copyCount(dropTarget.parentId)
        const unchanged = dragNodeIds.every(function(id) { return editor.parentOf(id) === dropTarget.parentId })
        if (unchanged) return qsTr("Reorder in %1").arg(name)
        return copies > 1 ? qsTr("Into %1 (all %2 copies)").arg(name).arg(copies) : qsTr("Into %1").arg(name)
    }
    function dropRows() {
        const ids = dragNodeIds
        const target = dropTarget
        cancelRowDrag()
        if (!target || ids.length === 0) return
        // Where it went is shown, even in one that was closed.
        openedByDrop = target.parentId
        if (target.side === "into") editor.moveInto(ids, target.nodeId)
        else editor.moveBeside(ids, target.nodeId, target.side === "after")
        openedByDrop = ""
    }
    property string openedByDrop: ""

    // A changed tree opens again as it was: the same branches closed, at the same place.
    property var closedBranches: []
    property real treePlace: 0
    function rememberBranches() {
        const model = controller.assemblyTree
        const closed = []
        for (let row = 0; row < assemblyTree.rows; ++row) {
            const index = assemblyTree.index(row, 0)
            if (!assemblyTree.isExpanded(row) && model.hasChildren(index) && model.stableIdAt(index) !== openedByDrop)
                closed.push(model.stableIdAt(index))
        }
        closedBranches = closed
        treePlace = assemblyTree.contentY - assemblyTree.originY
    }
    function restoreBranches() {
        assemblyTree.expandRecursively()
        for (const nodeId of closedBranches) {
            const row = assemblyTree.rowAtIndex(controller.assemblyTree.indexForStableId(nodeId))
            if (row >= 0) assemblyTree.collapse(row)
        }
        closedBranches = []
        assemblyTree.contentY = assemblyTree.originY + treePlace
        assemblyTree.keepInBounds()
    }
    function textFieldFocused() {
        const item = root.Window.window ? root.Window.window.activeFocusItem : null
        return !!(item && typeof item.selectAll === "function" && "text" in item)
    }

    // -1: not enough to go on yet; 0: the projected finish has passed and work continues.
    function remainingText(seconds) {
        if (seconds < 0) return qsTr("estimating remaining time")
        if (seconds === 0) return qsTr("almost done")
        return qsTr("about %1 s remaining").arg(seconds)
    }

    // Tree search: every node whose name matches, in tree order, and the one shown.
    property var treeMatches: []
    property int treeMatchIndex: -1

    function runTreeSearch(text) {
        root.treeMatches = root.controller && root.controller.assemblyTree
            ? root.controller.assemblyTree.findNodes(text) : []
        root.treeMatchIndex = root.treeMatches.length > 0 ? 0 : -1
        root.showTreeMatch()
    }

    function stepTreeMatch(step) {
        if (root.treeMatches.length === 0) return
        root.treeMatchIndex = (root.treeMatchIndex + step + root.treeMatches.length) % root.treeMatches.length
        root.showTreeMatch()
    }

    // Selecting the match also expands its branch, scrolls to it (revealActiveNode) and
    // highlights it in the viewport, as clicking its row would.
    function showTreeMatch() {
        if (root.treeMatchIndex < 0 || !root.controller) return
        root.controller.selectNode(root.treeMatches[root.treeMatchIndex], false)
    }

    // Parts are out of place in the exploded view (#17).
    readonly property bool exploded: root.controller && root.controller.explode ? root.controller.explode.exploded : false
    // ... and on screen. In the Assembled view they are where the file has them, so measuring
    // is fine there.
    // Every selected part is transparent: Make transparent reads Make opaque.
    readonly property bool selectionTransparent: root.controller && root.controller.visibilityRevision >= 0
                                                 && root.controller.selectedNodeCount >= 0
                                                 && root.controller.isSelectionTransparent()
    readonly property bool explodedShowing: exploded && root.controller.explode.blend > 0.001

    function showTask(tool) {
        // Measuring works on the assembled model; the Measure button says so while parts
        // are moved, and its shortcut does nothing.
        if (tool === "measure" && root.explodedShowing) return
        if (root.activeTask === tool) {
            root.taskPanelVisible = !root.taskPanelVisible
            return
        }
        root.activeTask = tool
        root.taskPanelVisible = true
        if (tool === "section") root.controller.section.enabled = true
    }

    function revealActiveNode() {
        if (!root.controller || root.controller.activeNodeId === "") return
        const index = root.controller.assemblyTree.indexForStableId(root.controller.activeNodeId)
        if (!index.valid) return
        assemblyTree.expandToIndex(index)
        assemblyTree.positionViewAtIndex(index, TableView.AlignVCenter)
    }

    // Save the exploded layout (#17). The format follows the file's suffix; a drawing is seen
    // from the way the view faces now, with the screen's up as its up.
    function chooseExplodedExport() {
        if (!root.controller || !root.exploded) return
        if (root.controller.suggestedAssemblyExportFolderUrl.toString().length > 0)
            explodedExportDialog.currentFolder = root.controller.suggestedAssemblyExportFolderUrl
        explodedExportDialog.open()
    }

    Connections {
        target: root.controller
        function onDatumRequested() { root.showTask("datum") }
        function onExplodedExportRequested() { root.chooseExplodedExport() }
        function onSnapshotChanged() {
            root.activeTask = ""
            root.taskPanelVisible = false
            root.treeHoveredNodeId = ""
        }
        function onActiveNodeIdChanged() {
            if (root.renamingNodeId.length > 0 && root.controller.activeNodeId !== root.renamingNodeId) root.commitRename()
            Qt.callLater(root.revealActiveNode)
        }
    }

    // Both side panels can be dragged wider or narrower; the viewport keeps at least this.
    readonly property real viewportMinimumWidth: 360
    readonly property real sidePanelRoom: width - 4 * theme.spacing3 - viewportMinimumWidth

    RowLayout {
        id: workspaceRow
        anchors.fill: parent
        anchors.margins: root.theme.spacing3
        spacing: root.theme.spacing3

        ElevatedPanel {
            id: treePanel
            theme: root.theme
            // Draggable at its right edge, so a deep assembly's names get the room they need.
            Layout.preferredWidth: treeSplitter.effectiveWidth
            Layout.fillWidth: false
            Layout.fillHeight: true

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: root.theme.spacing3
                spacing: root.theme.spacing2 + 2
                PanelTitle {
                    theme: root.theme
                    text: qsTr("Assembly tree")
                    IconButton {
                        theme: root.theme
                        glyph: "expandAll"
                        Accessible.name: qsTr("Expand all")
                        enabled: assemblyTree.rows > 0
                        onClicked: assemblyTree.expandRecursively()
                        ThemedToolTip { theme: root.theme; text: qsTr("Expand all"); visible: parent.hovered }
                    }
                    IconButton {
                        theme: root.theme
                        glyph: "collapseAll"
                        Accessible.name: qsTr("Collapse all")
                        enabled: assemblyTree.rows > 0
                        // Keep the top level open: collapsing the root would leave one row.
                        onClicked: assemblyTree.collapseToTopLevel()
                        ThemedToolTip { theme: root.theme; text: qsTr("Collapse all"); visible: parent.hovered }
                    }
                }
                // The tree is not the file's any more.
                RowLayout {
                    objectName: "treeEditedRow"
                    Layout.fillWidth: true
                    visible: root.editor !== null && (root.editor.restructured || root.editor.renamed)
                    spacing: root.theme.spacing1
                    Label {
                        objectName: "treeEditedLabel"
                        Layout.fillWidth: true
                        text: !root.editor ? "" : root.editor.restructured ? qsTr("Restructured") : qsTr("Renamed")
                        color: root.theme.accent
                        font.pixelSize: root.theme.fontCaption
                        font.bold: true
                        elide: Text.ElideRight
                        HoverHandler { id: editedHover }
                        ThemedToolTip {
                            theme: root.theme
                            text: qsTr("Kept for this file and used in exports. The file itself is not changed.")
                            visible: editedHover.hovered
                        }
                    }
                    ThemedButton {
                        objectName: "resetStructureButton"
                        theme: root.theme
                        visible: root.editor !== null && root.editor.restructured
                        text: qsTr("Reset structure")
                        onClicked: root.editor.resetStructure()
                        ThemedToolTip { theme: root.theme; text: qsTr("Back to the file's own tree. Undo brings your changes back."); visible: parent.hovered }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: root.theme.spacing1
                    ThemedTextField {
                        id: treeSearch
                        theme: root.theme
                        Layout.fillWidth: true
                        placeholderText: Qt.platform.os === "osx" ? qsTr("Find part (⌘F)") : qsTr("Find part (Ctrl+F)")
                        Accessible.name: qsTr("Find part by name")
                        enabled: root.controller && root.controller.documentState === AppState.TreeReady
                        onTextChanged: treeSearchDelay.restart()
                        // Enter steps to the next match, Shift+Enter back; a search still
                        // waiting on its typing delay runs first.
                        function step(event) {
                            if (treeSearchDelay.running) {
                                treeSearchDelay.stop()
                                root.runTreeSearch(text)
                            } else {
                                root.stepTreeMatch((event.modifiers & Qt.ShiftModifier) ? -1 : 1)
                            }
                        }
                        Keys.onReturnPressed: function(event) { step(event) }
                        Keys.onEnterPressed: function(event) { step(event) }
                        Keys.onEscapePressed: text = ""
                        Timer {
                            id: treeSearchDelay
                            interval: 150
                            onTriggered: root.runTreeSearch(treeSearch.text)
                        }
                    }
                    Label {
                        visible: treeSearch.text.trim().length > 0
                        text: root.treeMatches.length === 0 ? qsTr("None")
                              : qsTr("%1/%2").arg(root.treeMatchIndex + 1).arg(root.treeMatches.length)
                        color: root.treeMatches.length === 0 ? root.theme.error : root.subduedForeground
                    }
                    IconButton {
                        theme: root.theme
                        visible: root.treeMatches.length > 1
                        glyph: "chevronUp"
                        Accessible.name: qsTr("Previous match")
                        onClicked: root.stepTreeMatch(-1)
                    }
                    IconButton {
                        theme: root.theme
                        visible: root.treeMatches.length > 1
                        glyph: "chevronDown"
                        Accessible.name: qsTr("Next match")
                        onClicked: root.stepTreeMatch(1)
                    }
                }
                // Cmd/Ctrl+A: every part shown, in the tree and the view; a text field keeps it.
                Shortcut {
                    objectName: "inspectSelectAllShortcut"
                    sequences: [StandardKey.SelectAll]
                    enabled: root.visible && root.controller !== null && !root.textFieldFocused()
                    onActivated: root.controller.selectAllParts()
                }
                Shortcut {
                    sequences: [StandardKey.Find]
                    enabled: root.visible && treeSearch.enabled
                    onActivated: { treeSearch.forceActiveFocus(); treeSearch.selectAll() }
                }
                TreeView {
                    id: assemblyTree
                    objectName: "assemblyTree"
                    model: root.controller ? root.controller.assemblyTree : null
                    clip: true
                    selectionBehavior: TableView.SelectRows
                    palette.text: root.theme.onSurface
                    palette.windowText: root.theme.onSurface
                    columnWidthProvider: function() { return width }
                    function collapseToTopLevel() {
                        collapseRecursively()
                        expand(0)
                        Qt.callLater(function() { if (rows > 0) positionViewAtRow(0, TableView.AlignTop) })
                    }
                    // Fewer rows (a collapsed node, a cleared search, another file) leave the view
                    // scrolled past its last row, looking empty: TableView does not come back into
                    // bounds by itself. Only as far as needed, so collapsing a node keeps the place.
                    function keepInBounds() {
                        if (moving || dragging) return
                        forceLayout()
                        returnToBounds()
                    }
                    onRowsChanged: Qt.callLater(keepInBounds)
                    // The mouse drags rows, not the list; wheel, trackpad and touch scroll it.
                    // (From Qt 6.9; before that the row's own drag takes the press over.)
                    Component.onCompleted: if ("acceptedButtons" in assemblyTree) assemblyTree.acceptedButtons = Qt.NoButton
                    Timer {
                        interval: 30
                        repeat: true
                        running: root.dragNodeIds.length > 0
                        onTriggered: {
                            const at = assemblyTree.mapFromItem(root, root.dragPoint.x, root.dragPoint.y)
                            const step = at.y < 20 ? -8 : at.y > assemblyTree.height - 20 ? 8 : 0
                            if (step === 0) return
                            const end = assemblyTree.originY + Math.max(0, assemblyTree.contentHeight - assemblyTree.height)
                            assemblyTree.contentY = Math.max(assemblyTree.originY, Math.min(end, assemblyTree.contentY + step))
                            // Other rows are under the pointer now.
                            root.dragRowsTo(root.dragScenePoint)
                        }
                    }
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    // Where dragged rows would go between others: a line that starts at the names
                    // of its level, and one down to it from the sub-assembly it is in.
                    Item {
                        id: dropLine
                        objectName: "treeDropLine"
                        parent: assemblyTree.contentItem
                        z: 10
                        visible: root.dropTarget !== null && root.dropTarget.side !== "into"
                        readonly property int level: root.dropTarget ? root.dropTarget.depth : 0
                        readonly property int parentRow: {
                            if (!visible || root.dropTarget.parentId.length === 0) return -1
                            return assemblyTree.rowAtIndex(root.controller.assemblyTree.indexForStableId(root.dropTarget.parentId))
                        }
                        x: root.treeIndent(level) + 20
                        y: root.dropTarget ? Math.max(1, root.dropTarget.gapY) - 1 : 0
                        width: assemblyTree.width - x - root.theme.spacing1
                        height: 2
                        Rectangle { anchors.fill: parent; color: root.theme.accent }
                        Rectangle {
                            x: -7; y: -3; width: 8; height: 8; radius: 4
                            color: root.theme.surfaceRaised
                            border.color: root.theme.accent
                            border.width: 2
                        }
                        // Rows are all one height, so the parent's place is known even scrolled away.
                        Rectangle {
                            readonly property int rowsUp: dropLine.parentRow < 0 ? 0
                                : Math.round(dropLine.y / root.theme.rowCompact) - dropLine.parentRow - 1
                            visible: rowsUp > 0
                            x: root.treeIndent(Math.max(0, dropLine.level - 1)) + 9 - dropLine.x
                            y: -height
                            width: 2
                            height: rowsUp * root.theme.rowCompact
                            color: root.theme.accent
                            opacity: 0.5
                        }
                    }
                    delegate: TreeViewDelegate {
                        id: treeDelegate
                        objectName: "treeRow-" + stableId
                        required property string name
                        required property string stableId
                        required property int definitionQuantity
                        // 0 shown, 1 partly hidden, 2 hidden (#14). Reads the revision so it
                        // updates whenever anything is hidden or shown.
                        readonly property int visibilityState: root.controller && root.controller.visibilityRevision >= 0
                            ? root.controller.nodeVisibilityState(stableId) : 0
                        // The same for transparency: 0 opaque, 1 partly, 2 transparent.
                        readonly property int transparencyState: root.controller && root.controller.visibilityRevision >= 0
                            ? root.controller.nodeTransparencyState(stableId) : 0
                        readonly property bool renaming: root.renamingNodeId.length > 0 && root.renamingNodeId === stableId
                        // Exports leave out a sub-assembly with nothing in it.
                        readonly property bool emptyAssembly: !hasChildren && root.editor !== null && root.editRevision >= 0
                                                              && root.editor.isAssembly(stableId)
                        // Dragged rows would go into it, by its row or by a gap among its components.
                        readonly property bool receiving: root.dropTarget !== null && root.dropTarget.parentId === stableId
                        readonly property bool dragged: root.dragNodeIds.indexOf(stableId) >= 0
                        opacity: dragged ? 0.45 : 1
                        highlighted: root.controller && root.controller.selectedNodeIds.indexOf(stableId) >= 0
                        implicitHeight: root.theme.rowCompact
                        // Keep the label centered against the complete selection
                        // row. TreeViewDelegate otherwise offsets its content box
                        // for indentation, which makes selected labels look shifted.
                        leftPadding: 0
                        rightPadding: 0
                        topPadding: 0
                        bottomPadding: 0
                        palette.buttonText: root.theme.onSurface
                        palette.text: root.theme.onSurface
                        palette.windowText: root.theme.onSurface
                        palette.highlightedText: root.theme.onSurface
                        palette.base: root.theme.surfaceRaised
                        palette.alternateBase: root.theme.surfaceSubtle
                        palette.highlight: "transparent"
                        // Qt's default indicator is a 40 px ColorImage sized for a
                        // standard Button row that clips/misaligns in our compact
                        // 28 px rows, and its click-to-toggle wiring is a C++-side
                        // TapHandler on the indicator item that competes with the
                        // row's own TapHandler below (needed for selection and the
                        // context menu) for the same tap — unreliably, in practice.
                        // Disabling it and rendering an explicit ThemedToolButton in
                        // contentItem instead (below) — the same real, interactive
                        // button already used for this in Export's component list —
                        // sidesteps that ambiguity entirely: a proper AbstractButton
                        // reliably claims its own press events ahead of a sibling
                        // TapHandler, exactly as it already does in Export.
                        indicator: null
                        background: Rectangle {
                            radius: root.theme.radius1
                            color: treeDelegate.highlighted ? root.theme.accentTint
                                   : treeHover.hovered ? root.theme.accentTint
                                                       : "transparent"
                            opacity: treeDelegate.highlighted ? 1 : (treeHover.hovered ? 0.6 : 1)

                            Rectangle {
                                visible: treeDelegate.highlighted
                                anchors.left: parent.left
                                anchors.top: parent.top
                                anchors.bottom: parent.bottom
                                width: 2
                                color: root.theme.accent
                            }

                            Behavior on color {
                                ColorAnimation { duration: root.theme.durInstant }
                            }

                            // The sub-assembly dragged rows would go into.
                            Rectangle {
                                objectName: treeDelegate.receiving ? "treeReceivingRow" : ""
                                anchors.fill: parent
                                visible: treeDelegate.receiving
                                radius: root.theme.radius1
                                color: root.theme.accentTint
                                border.color: root.theme.accent
                                border.width: root.dropTarget && root.dropTarget.side === "into" ? 2 : 1
                            }
                        }
                        contentItem: RowLayout {
                            implicitHeight: root.theme.rowCompact
                            spacing: root.theme.spacing1

                            Item {
                                Layout.preferredWidth: root.treeIndent(treeDelegate.depth)
                                Layout.preferredHeight: 1
                            }

                            IconButton {
                                id: disclosureButton
                                theme: root.theme
                                // A 20 px square with radius.1: 4 px clear of the 28 px row's
                                // edges, concentric with its highlight.
                                Layout.preferredWidth: 20
                                Layout.preferredHeight: 20
                                Layout.alignment: Qt.AlignVCenter
                                cornerRadius: root.theme.radius1
                                visible: treeDelegate.hasChildren
                                glyph: treeDelegate.expanded ? "chevronDown" : "chevronRight"
                                Accessible.name: treeDelegate.expanded
                                                 ? qsTr("Collapse %1").arg(treeDelegate.name)
                                                 : qsTr("Expand %1").arg(treeDelegate.name)
                                onClicked: assemblyTree.toggleExpanded(treeDelegate.row)
                            }
                            Item {
                                visible: !disclosureButton.visible
                                Layout.preferredWidth: 20
                                Layout.preferredHeight: 1
                            }

                            Label {
                                id: treeLabel
                                Layout.fillWidth: true
                                visible: !treeDelegate.renaming
                                rightPadding: root.theme.spacing1
                                // A hidden part reads as absent; a partly hidden assembly as dimmed.
                                opacity: treeDelegate.visibilityState === 2 ? 0.42 : 1
                                font.italic: treeDelegate.visibilityState === 2
                                text: treeDelegate.emptyAssembly ? qsTr("%1  (empty)").arg(name)
                                      : definitionQuantity > 0 ? qsTr("%1  %2x").arg(name).arg(definitionQuantity) : name
                                color: root.foreground
                                elide: Text.ElideRight
                                horizontalAlignment: Text.AlignLeft
                                verticalAlignment: Text.AlignVCenter
                                // The whole name when the panel cuts it short, and the file's when
                                // it was given another.
                                readonly property string original: root.editor && root.editRevision >= 0 && root.editor.isRenamed(treeDelegate.stableId)
                                                                   ? root.editor.sourceName(treeDelegate.stableId) : ""
                                ThemedToolTip {
                                    theme: root.theme
                                    text: treeDelegate.emptyAssembly ? qsTr("Nothing in it: exports leave it out")
                                          : treeLabel.original.length === 0 ? treeLabel.text
                                          : treeLabel.truncated ? qsTr("%1\nOriginal: %2").arg(treeLabel.text).arg(treeLabel.original)
                                                                : qsTr("Original: %1").arg(treeLabel.original)
                                    visible: treeHover.hovered && root.dragNodeIds.length === 0
                                             && (treeLabel.truncated || treeLabel.original.length > 0 || treeDelegate.emptyAssembly)
                                }
                            }
                            ThemedTextField {
                                id: renameField
                                objectName: visible ? "treeRenameField" : ""
                                theme: root.theme
                                Layout.fillWidth: true
                                Layout.rightMargin: root.theme.spacing1
                                implicitHeight: 24
                                topPadding: 0
                                bottomPadding: 0
                                visible: treeDelegate.renaming
                                selectByMouse: true
                                Accessible.name: qsTr("New name")
                                function start() {
                                    text = root.renameText
                                    forceActiveFocus()
                                    selectAll()
                                }
                                onVisibleChanged: if (visible) start()
                                // A row made for a branch just opened has it from the start.
                                Component.onCompleted: if (visible) start()
                                onTextEdited: root.renameText = text
                                Keys.onEscapePressed: root.cancelRename()
                                Keys.onReturnPressed: if (root.renameProblem.length === 0) root.commitRename()
                                Keys.onEnterPressed: if (root.renameProblem.length === 0) root.commitRename()
                                onActiveFocusChanged: if (!activeFocus && treeDelegate.renaming) root.commitRename()
                                Connections {
                                    target: root
                                    enabled: treeDelegate.renaming
                                    // Nothing typed yet: the name of what is now being renamed.
                                    function onRenameOnlyThisChanged() {
                                        const untouched = root.renameText === root.editor.partName(root.renamingNodeId)
                                                       || root.renameText === root.editor.displayName(root.renamingNodeId)
                                        if (!untouched) return
                                        root.renameText = root.renameStart()
                                        renameField.start()
                                    }
                                }
                            }

                            // Like the eye beside it: always shown for a transparent or partly
                            // transparent row, on hover otherwise. Not for a hidden one, which
                            // draws nothing to see through.
                            IconButton {
                                id: transparencyToggle
                                objectName: "treeTransparencyToggle"
                                theme: root.theme
                                visible: treeDelegate.visibilityState !== 2 && !treeDelegate.renaming
                                // 22 px with radius.1: 3 px clear of the row's edges.
                                Layout.preferredWidth: 22
                                Layout.preferredHeight: 22
                                Layout.alignment: Qt.AlignVCenter
                                cornerRadius: root.theme.radius1
                                glyph: "transparent"
                                iconColor: treeDelegate.transparencyState === 2 ? root.theme.accent : root.foreground
                                opacity: treeDelegate.transparencyState !== 0 || treeHover.hovered || hovered ? 1 : 0
                                enabled: opacity > 0
                                Accessible.name: treeDelegate.transparencyState === 2
                                                 ? qsTr("Make %1 opaque").arg(treeDelegate.name)
                                                 : qsTr("Make %1 transparent").arg(treeDelegate.name)
                                onClicked: root.controller.setNodeTransparent(treeDelegate.stableId, treeDelegate.transparencyState !== 2)
                                ThemedToolTip {
                                    theme: root.theme
                                    text: treeDelegate.transparencyState === 2 ? qsTr("Transparent — click to make opaque")
                                          : treeDelegate.transparencyState === 1 ? qsTr("Partly transparent — click to make all transparent")
                                                                                 : qsTr("Make transparent")
                                    visible: transparencyToggle.hovered
                                }
                            }

                            // Always shown for a hidden or partly hidden row; on hover otherwise.
                            IconButton {
                                id: visibilityToggle
                                theme: root.theme
                                visible: !treeDelegate.renaming
                                Layout.preferredWidth: 22
                                Layout.preferredHeight: 22
                                Layout.alignment: Qt.AlignVCenter
                                Layout.rightMargin: root.theme.spacing1
                                cornerRadius: root.theme.radius1
                                glyph: treeDelegate.visibilityState === 0 ? "eye" : "hide"
                                opacity: treeDelegate.visibilityState !== 0 || treeHover.hovered || hovered ? 1 : 0
                                enabled: opacity > 0
                                Accessible.name: treeDelegate.visibilityState === 2
                                                 ? qsTr("Show %1").arg(treeDelegate.name) : qsTr("Hide %1").arg(treeDelegate.name)
                                onClicked: root.controller.setNodeHidden(treeDelegate.stableId, treeDelegate.visibilityState !== 2)
                                ThemedToolTip {
                                    theme: root.theme
                                    text: treeDelegate.visibilityState === 2 ? qsTr("Hidden — click to show")
                                          : treeDelegate.visibilityState === 1 ? qsTr("Partly hidden — click to hide all")
                                                                               : qsTr("Hide")
                                    visible: visibilityToggle.hovered
                                }
                            }
                        }
                        HoverHandler {
                            id: treeHover
                            onHoveredChanged: {
                                if (hovered) root.treeHoveredNodeId = stableId
                                else if (root.treeHoveredNodeId === stableId) root.treeHoveredNodeId = ""
                            }
                        }
                        onStableIdChanged: if (treeHover.hovered) root.treeHoveredNodeId = stableId
                        TapHandler {
                            id: rowTap
                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                            onTapped: function(eventPoint, button) {
                                if (button === Qt.RightButton) {
                                    if (root.controller.selectedNodeIds.indexOf(stableId) < 0)
                                        root.controller.setActiveNodeId(stableId)
                                    root.commitRename()
                                    treeContextMenu.targetNodeId = stableId
                                    // At the cursor: the position here is the row's own, and the
                                    // menu belongs to another item, so it opened offset upward.
                                    treeContextMenu.popup()
                                    return
                                }
                                // The modifiers are the handler point's: the event point passed
                                // in has none, which left every click a plain one.
                                root.treeClicked(treeDelegate.row, stableId, rowTap.point.modifiers)
                            }
                            onDoubleTapped: function(eventPoint, button) {
                                if (button === Qt.LeftButton && rowTap.point.modifiers === Qt.NoModifier)
                                    root.beginRename(treeDelegate.stableId)
                            }
                        }
                        DragHandler {
                            id: rowDrag
                            target: null
                            enabled: root.editor !== null && root.editRevision >= 0 && !treeDelegate.renaming
                                     && root.editor.canMove(treeDelegate.stableId)
                            // A finger scrolls the tree.
                            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                            onActiveChanged: {
                                if (active) {
                                    root.commitRename()
                                    // From where it was pressed, which is a few pixels back.
                                    root.beginRowDrag(treeDelegate.stableId, treeDelegate.depth, centroid.scenePressPosition)
                                    root.dragRowsTo(centroid.scenePosition)
                                } else if (root.dragNodeIds.length > 0) {
                                    root.dropRows()
                                }
                            }
                            onCentroidChanged: if (active) root.dragRowsTo(centroid.scenePosition)
                            // Taken away (another window, a modal): nothing moves.
                            onCanceled: root.cancelRowDrag()
                        }
                    }
                }

                Component.onCompleted: Qt.callLater(function() { if (assemblyTree.rows > 0) assemblyTree.expandRecursively() })
                Connections {
                    target: root.controller ? root.controller.assemblyTree : null
                    function onModelReset() { Qt.callLater(function() { assemblyTree.expandRecursively() }) }
                    function onLayoutAboutToBeChanged() { root.rememberBranches() }
                    function onLayoutChanged() { Qt.callLater(root.restoreBranches) }
                }
                Shortcut {
                    sequence: "F2"
                    enabled: root.visible && root.editor !== null && root.controller.activeNodeId.length > 0 && !root.textFieldFocused()
                    onActivated: root.beginRename(root.controller.activeNodeId)
                }

                // What the name being typed is given to, and what is wrong with it.
                ColumnLayout {
                    objectName: "renameScopeRow"
                    Layout.fillWidth: true
                    visible: root.renamingNodeId.length > 0
                    spacing: root.theme.spacing1
                    Label {
                        objectName: "renameScopeLabel"
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        color: root.foreground
                        text: root.renameCopies > 1 && !root.renameOnlyThis ? qsTr("Renames the part: all %1 copies").arg(root.renameCopies)
                              : root.renameCopies > 1 ? qsTr("Renames this copy only") : qsTr("Renames the part")
                    }
                    ThemedCheckBox {
                        objectName: "renameOnlyThis"
                        theme: root.theme
                        visible: root.renameCopies > 1
                        // Without taking the focus, which would end the renaming.
                        focusPolicy: Qt.NoFocus
                        text: qsTr("This copy only")
                        checked: root.renameOnlyThis
                        onToggled: {
                            root.renameOnlyThis = checked
                            checked = Qt.binding(function() { return root.renameOnlyThis })
                        }
                    }
                    Label {
                        objectName: "renameWarning"
                        Layout.fillWidth: true
                        visible: text.length > 0
                        wrapMode: Text.WordWrap
                        color: root.renameProblem.length > 0 ? root.theme.error : root.theme.warning
                        text: root.renameProblem.length > 0 ? root.renameProblem
                              : root.editor && root.renamingNodeId.length > 0 && !root.renameOnlyThis
                                ? root.editor.nameWarning(root.renamingNodeId, root.renameText) : ""
                    }
                }
                // What the last change also did ("Applied to all 4 copies of Carriage"), or why not.
                RowLayout {
                    Layout.fillWidth: true
                    visible: root.renamingNodeId.length === 0 && root.editor !== null && root.editor.message.length > 0
                             && root.activeTask !== "datum"
                    Label {
                        objectName: "treeEditMessage"
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        color: root.foreground
                        text: root.editor ? root.editor.message : ""
                    }
                    IconButton {
                        theme: root.theme
                        Layout.alignment: Qt.AlignTop
                        glyph: "close"
                        Accessible.name: qsTr("Dismiss")
                        onClicked: root.editor.clearMessage()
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
            Loader {
                id: viewportLoader
                anchors.fill: parent
                // Inset by the panel's own corner radius so the viewport's
                // square corners don't paint over the rounded card boundary.
                anchors.margins: root.theme.radius3
                active: root.controller && (root.controller.documentState === AppState.Opening
                                            || root.controller.documentState === AppState.TreeReady)
                source: "StepViewport.qml"
                onLoaded: {
                    item.controller = root.controller
                    item.theme = root.theme
                    item.measurementActive = Qt.binding(function() {
                        return root.activeTask === "measure" && root.taskPanelVisible
                    })
                    item.explodedLayoutEnabled = true
                    item.explodeToolActive = Qt.binding(function() {
                        return root.activeTask === "explode" && root.taskPanelVisible
                    })
                    item.sectionToolActive = Qt.binding(function() {
                        return root.activeTask === "section" && root.taskPanelVisible
                    })
                    item.datumToolActive = Qt.binding(function() {
                        return root.activeTask === "datum" && root.taskPanelVisible
                    })
                    item.externalHighlightNodeId = Qt.binding(function() {
                        return root.treeHoveredNodeId
                    })
                    item.toolRequested.connect(function(tool) {
                        if (tool === "close") {
                            root.taskPanelVisible = false
                        } else if (tool === "colour") {
                            contextPanel.chooseColour()
                        } else if (tool === "material") {
                            contextPanel.chooseMaterial()
                        } else if (tool === "rename") {
                            root.beginRename(root.controller.activeNodeId)
                        } else if (tool === "group") {
                            root.groupSelected()
                        } else if (tool !== "properties") {
                            root.showTask(tool)
                        }
                    })
                    item.openFileRequested.connect(function() { root.openFileRequested() })
                    item.savePictureRequested.connect(function() { captureDialog.open() })
                    // A document that arrives already loaded -- a tab dragged into a new
                    // window (#15) -- has no geometry streaming in, so ask for a replay.
                    if (root.controller.documentState === AppState.TreeReady) {
                        Qt.callLater(function() { if (root.controller) root.controller.replayGeometry() })
                        item.requestFit()
                    }
                }
            }
            Column {
                anchors.centerIn: parent
                visible: !root.controller || root.controller.documentState !== AppState.TreeReady
                         || (root.controller.importInProgress && (!viewportLoader.item || !viewportLoader.item.hasSceneBounds))
                width: Math.min(viewport.width - 48, 520)
                spacing: 8

                Label {
                    width: parent.width
                    text: root.controller && root.controller.importInProgress ? root.controller.importStage
                        : root.controller && root.controller.documentState === AppState.WorkerFailed ? qsTr("Could not open assembly")
                        : root.controller && root.controller.documentState === AppState.Invalid ? qsTr("File could not be opened")
                        : qsTr("Open a STEP assembly to inspect it")
                    color: root.controller && (root.controller.documentState === AppState.WorkerFailed
                                                || root.controller.documentState === AppState.Invalid) ? root.theme.error : root.foreground
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }

                Label {
                    width: parent.width
                    visible: root.controller && root.controller.errorMessage.length > 0
                    text: root.controller ? root.controller.errorMessage : ""
                    color: root.subduedForeground
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }

                ThemedProgressBar {
                    theme: root.theme
                    width: parent.width
                    visible: root.controller && root.controller.importInProgress
                    from: 0
                    to: 1
                    value: root.controller ? root.controller.importProgress : 0
                }

                Label {
                    width: parent.width
                    visible: root.controller && root.controller.importInProgress
                    text: root.controller ? qsTr("%1%  •  %2 s  •  %3").arg(Math.round(root.controller.importProgress * 100)).arg(root.controller.importElapsedSeconds)
                        .arg(root.remainingText(root.controller.importEtaSeconds)) : ""
                    color: root.subduedForeground
                    horizontalAlignment: Text.AlignHCenter
                }

                ThemedButton {
                    theme: root.theme
                    anchors.horizontalCenter: parent.horizontalCenter
                    visible: root.controller && root.controller.importInProgress
                    text: root.controller && root.controller.previewReady
                        ? qsTr("Cancel refinement") : qsTr("Cancel import")
                    onClicked: root.controller.cancelImport()
                }
            }
            Rectangle {
                anchors.top: parent.top
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.topMargin: 16
                width: Math.min(parent.width - 32, 480)
                implicitHeight: refinementProgress.implicitHeight + 18
                radius: root.theme.radius2
                color: root.theme.surfaceRaised
                border.color: root.theme.border
                visible: root.controller && root.controller.documentState === AppState.TreeReady
                         && root.controller.importInProgress && viewportLoader.item && viewportLoader.item.hasSceneBounds
                z: 2

                Column {
                    id: refinementProgress
                    anchors.fill: parent
                    anchors.margins: 9
                    spacing: root.theme.spacing2
                    Label {
                        width: parent.width
                        text: root.controller ? root.controller.importStage : ""
                        color: root.foreground
                        font.bold: true
                    }
                    ThemedProgressBar {
                        theme: root.theme
                        width: parent.width
                        from: 0
                        to: 1
                        value: root.controller ? root.controller.importProgress : 0
                    }
                    RowLayout {
                        width: parent.width
                        Label {
                            Layout.fillWidth: true
                            text: root.controller ? qsTr("%1%  •  %2 s  •  %3")
                                .arg(Math.round(root.controller.importProgress * 100)).arg(root.controller.importElapsedSeconds)
                                .arg(root.remainingText(root.controller.importEtaSeconds)) : ""
                            color: root.subduedForeground
                        }
                        ThemedButton {
                            theme: root.theme
                            text: qsTr("Cancel refinement")
                            onClicked: root.controller.cancelImport()
                        }
                    }
                }
            }
            InspectionDock {
                objectName: "inspectionDock"
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 10
                availableWidth: parent.width - 2 * root.theme.spacing3
                openTool: root.taskPanelVisible ? root.activeTask : ""
                viewerPresentation: root.controller ? root.controller.viewerPresentation : AppState.Full
                exploded: root.exploded
                measureBlocked: root.explodedShowing
                selectionTransparent: root.selectionTransparent
                theme: root.theme
                onToolTriggered: function(tool) {
                    if (tool === "fit") root.controller.fitView()
                    else if (tool === "isolate") {
                        root.controller.toggleIsolateActiveNode()
                    } else if (tool === "hide") root.controller.hideActiveNode()
                    else if (tool === "transparent") root.controller.toggleTransparentSelection()
                    else if (tool === "section" || tool === "measure" || tool === "capture" || tool === "explode" || tool === "views") root.showTask(tool)
                }
            }
        }

        ContextPanel {
            id: contextPanel
            Layout.preferredWidth: contextSplitter.effectiveWidth
            Layout.fillWidth: false
            Layout.fillHeight: true
            controller: root.controller
            theme: root.theme
            onRenameRequested: root.beginRename(root.controller.activeNodeId)
        }
    }

    // What is being dragged, by the pointer.
    Rectangle {
        objectName: "treeDragTag"
        visible: root.dragNodeIds.length > 0
        x: root.dragPoint.x + 14
        y: root.dragPoint.y + 10
        z: 10
        width: dragColumn.implicitWidth + 16
        height: dragColumn.implicitHeight + 8
        radius: root.theme.radius1
        color: root.theme.surfaceRaised
        border.color: root.dropTarget ? root.theme.accent : root.theme.border
        opacity: root.dropTarget ? 1 : 0.8
        Column {
            id: dragColumn
            anchors.centerIn: parent
            Label {
                color: root.foreground
                font.bold: true
                text: root.dragNodeIds.length === 1 && root.editor ? root.editor.displayName(root.dragNodeIds[0])
                                                                  : qsTr("%1 components").arg(root.dragNodeIds.length)
            }
            Label {
                objectName: "treeDropText"
                color: root.dropTarget ? root.theme.accent : root.theme.muted
                font.pixelSize: root.theme.fontCaption
                text: root.dropText
            }
        }
    }
    Shortcut {
        sequence: "Esc"
        enabled: root.dragNodeIds.length > 0
        onActivated: root.cancelRowDrag()
    }

    MoveToDialog {
        id: moveToDialog
        theme: root.theme
        editor: root.editor
    }

    PanelSplitter {
        id: treeSplitter
        objectName: "inspectTreeSplitter"
        theme: root.theme
        preferences: root.preferences
        key: "inspectTree"
        panel: treePanel
        gap: workspaceRow.spacing
        defaultWidth: 248
        minimumWidth: 180
        maximumWidth: Math.min(640, root.sidePanelRoom - contextSplitter.staticWidth)
    }
    PanelSplitter {
        id: contextSplitter
        objectName: "inspectPropertiesSplitter"
        theme: root.theme
        preferences: root.preferences
        key: "inspectProperties"
        panel: contextPanel
        panelOnLeft: false
        gap: workspaceRow.spacing
        defaultWidth: 300
        minimumWidth: 260
        maximumWidth: Math.min(560, root.sidePanelRoom - treeSplitter.effectiveWidth)
    }

    ThemedMenu {
        id: treeContextMenu
        objectName: "treeContextMenu"
        theme: root.theme
        property string targetNodeId: ""
        readonly property bool editable: root.editor !== null && root.editRevision >= 0 && targetNodeId.length > 0
        readonly property bool movable: editable && root.editor.canMove(targetNodeId)
        readonly property bool assembly: editable && root.editor.isAssembly(targetNodeId)
        ThemedMenuItem {
            theme: treeContextMenu.theme
            text: qsTr("Fit selection")
            enabled: treeContextMenu.targetNodeId.length > 0
            onTriggered: if (viewportLoader.item) viewportLoader.item.fitSelection()
        }
        ThemedMenuSeparator { theme: treeContextMenu.theme }
        ThemedMenuItem {
            theme: treeContextMenu.theme
            text: root.controller && root.controller.viewerPresentation === AppState.Isolate ? qsTr("Exit isolate") : qsTr("Isolate")
            enabled: treeContextMenu.targetNodeId.length > 0
            onTriggered: root.controller.toggleIsolateActiveNode()
        }
        ThemedMenuItem { theme: treeContextMenu.theme; text: qsTr("Hide"); enabled: treeContextMenu.targetNodeId.length > 0; onTriggered: root.controller.hideActiveNode() }
        ThemedMenuItem { theme: treeContextMenu.theme; text: root.selectionTransparent ? qsTr("Make opaque") : qsTr("Make transparent"); enabled: treeContextMenu.targetNodeId.length > 0; onTriggered: root.controller.toggleTransparentSelection() }
        ThemedMenuItem { theme: treeContextMenu.theme; text: qsTr("Make others transparent"); enabled: treeContextMenu.targetNodeId.length > 0; onTriggered: root.controller.makeOthersTransparent() }
        ThemedMenuItem {
            theme: treeContextMenu.theme
            // Read when the menu opens: the selection is the part right-clicked by then.
            text: treeContextMenu.targetNodeId.length > 0 && root.controller && root.controller.visibilityRevision >= 0
                  && !root.controller.selectionSelectable() ? qsTr("Make selectable") : qsTr("Make unselectable")
            enabled: treeContextMenu.targetNodeId.length > 0
            onTriggered: root.controller.setSelectionSelectable(!root.controller.selectionSelectable())
        }
        ThemedMenuItem { theme: treeContextMenu.theme; text: qsTr("Show all"); onTriggered: root.controller.showAllNodes() }
        ThemedMenuItem { theme: treeContextMenu.theme; text: qsTr("Undo visibility change"); enabled: root.controller && root.controller.canRestoreVisibility; onTriggered: root.controller.restoreVisibility() }
        ThemedMenuSeparator { theme: treeContextMenu.theme }
        ThemedMenuItem {
            theme: treeContextMenu.theme
            text: qsTr("Rename…")
            enabled: treeContextMenu.editable && root.editor.canRename(treeContextMenu.targetNodeId)
            // Once the menu has closed and given the focus back.
            onTriggered: {
                const nodeId = treeContextMenu.targetNodeId
                Qt.callLater(function() { root.beginRename(nodeId) })
            }
        }
        ThemedMenuItem {
            theme: treeContextMenu.theme
            visible: treeContextMenu.editable && root.editor.isRenamed(treeContextMenu.targetNodeId)
            text: qsTr("Revert name")
            onTriggered: root.editor.revertName(treeContextMenu.targetNodeId)
        }
        ThemedMenuItem {
            theme: treeContextMenu.theme
            text: qsTr("Move to…")
            enabled: treeContextMenu.movable
            onTriggered: moveToDialog.choose(root.controller.selectedNodeIds)
        }
        ThemedMenuItem {
            theme: treeContextMenu.theme
            text: qsTr("Move up a level")
            enabled: treeContextMenu.movable && root.editor.canMoveUp(treeContextMenu.targetNodeId)
            onTriggered: root.editor.moveUp(root.controller.selectedNodeIds)
        }
        ThemedMenuItem {
            theme: treeContextMenu.theme
            text: qsTr("Group into new sub-assembly")
            enabled: treeContextMenu.movable
            onTriggered: root.groupSelected()
        }
        ThemedMenuItem {
            theme: treeContextMenu.theme
            visible: treeContextMenu.assembly
            text: qsTr("Add empty sub-assembly")
            onTriggered: root.addEmptySubassembly(treeContextMenu.targetNodeId)
        }
        ThemedMenuItem {
            theme: treeContextMenu.theme
            visible: treeContextMenu.assembly && treeContextMenu.movable
            text: qsTr("Dissolve")
            onTriggered: root.editor.dissolve(root.controller.selectedNodeIds)
        }
        ThemedMenuItem {
            theme: treeContextMenu.theme
            visible: treeContextMenu.assembly
            text: qsTr("Flatten")
            onTriggered: root.editor.flatten(treeContextMenu.targetNodeId)
        }
        ThemedMenuItem {
            theme: treeContextMenu.theme
            visible: treeContextMenu.assembly && treeContextMenu.movable && root.editor.copyCount(treeContextMenu.targetNodeId) > 1
            text: qsTr("Make this copy unique")
            onTriggered: root.editor.makeUnique(treeContextMenu.targetNodeId)
        }
        ThemedMenuSeparator { theme: treeContextMenu.theme }
        ThemedMenuItem {
            theme: treeContextMenu.theme
            text: root.controller && root.controller.selectedNodeCount > 1
                  ? qsTr("Set colour of %1 parts…").arg(root.controller.selectedNodeCount) : qsTr("Set colour…")
            enabled: treeContextMenu.targetNodeId.length > 0
            onTriggered: contextPanel.chooseColour()
        }
        ThemedMenuItem {
            theme: treeContextMenu.theme
            text: root.controller && root.controller.selectedNodeCount > 1
                  ? qsTr("Set material of %1 parts…").arg(root.controller.selectedNodeCount) : qsTr("Set material…")
            enabled: treeContextMenu.targetNodeId.length > 0
            onTriggered: contextPanel.chooseMaterial()
        }
        ThemedMenuSeparator { theme: treeContextMenu.theme; visible: root.exploded }
        ThemedMenuItem {
            theme: treeContextMenu.theme
            visible: root.exploded
            text: qsTr("Reset position")
            enabled: {
                const revision = root.controller ? root.controller.explode.revision : -1
                return revision >= 0 && treeContextMenu.targetNodeId.length > 0
                        && root.controller.explode.canReset(treeContextMenu.targetNodeId)
            }
            onTriggered: root.controller.explode.resetNode(treeContextMenu.targetNodeId)
        }
        ThemedMenuItem {
            theme: treeContextMenu.theme
            visible: root.exploded
            text: qsTr("Reset exploded view")
            onTriggered: if (viewportLoader.item) viewportLoader.item.animateExplodeReset()
        }
    }

    // The open tool's panel, in a window the user can drag out of the way or minimise.
    FloatingToolWindow {
        id: taskWindow
        objectName: "taskWindow"
        theme: root.theme
        shown: root.activeTask !== "" && root.taskPanelVisible
        // Clear of the properties panel and above the toolbar, where the panel always opened.
        defaultRightMargin: contextPanel.width + 2 * root.theme.spacing3 + 2
        title: root.activeTask === "measure" ? qsTr("Measure")
             : root.activeTask === "section" ? qsTr("Section")
             : root.activeTask === "explode" ? qsTr("Exploded view")
             : root.activeTask === "datum" ? qsTr("Datum")
             : root.activeTask === "views" ? qsTr("Views")
             : qsTr("Capture PNG")
        onCloseRequested: root.taskPanelVisible = false

        Loader {
            id: taskPanelLoader
            active: root.activeTask !== "" && root.taskPanelVisible
            source: root.activeTask === "measure" ? "MeasurementPanel.qml"
                  : root.activeTask === "section" ? "SectionPanel.qml"
                  : root.activeTask === "explode" ? "ExplodePanel.qml"
                  : root.activeTask === "datum" ? "DatumPanel.qml"
                  : root.activeTask === "views" ? "ViewsPanel.qml"
                  : "CapturePanel.qml"
            onLoaded: {
                item.theme = root.theme
                item.embedded = true
                if (root.activeTask === "measure") {
                    item.taskController = root.controller.measurement
                    item.viewport = Qt.binding(function() { return viewportLoader.item })
                } else if (root.activeTask === "section") {
                    item.taskController = root.controller.section
                    item.viewport = Qt.binding(function() { return viewportLoader.item })
                }
                else if (root.activeTask === "explode") {
                    item.taskController = root.controller.explode
                    item.documentController = root.controller
                    item.viewport = Qt.binding(function() { return viewportLoader.item })
                    item.autoExplodeRequested.connect(function(scopeId, factor) {
                        if (viewportLoader.item) viewportLoader.item.animateAutoExplode(scopeId, factor)
                    })
                    item.resetAllRequested.connect(function() {
                        if (viewportLoader.item) viewportLoader.item.animateExplodeReset()
                    })
                    item.exportRequested.connect(root.chooseExplodedExport)
                } else if (root.activeTask === "datum") {
                    item.taskController = root.editor
                    item.documentController = root.controller
                    item.viewport = Qt.binding(function() { return viewportLoader.item })
                } else if (root.activeTask === "views") {
                    item.documentController = root.controller
                    item.viewport = Qt.binding(function() { return viewportLoader.item })
                } else {
                    item.taskController = root.controller.capture
                    item.captureRequested.connect(function() { captureDialog.open() })
                    item.captureToClipboardRequested.connect(function() {
                        if (viewportLoader.item) viewportLoader.item.captureToClipboard()
                    })
                }
                item.closeRequested.connect(function() {
                    root.taskPanelVisible = false
                })
                if (root.activeTask === "section") {
                    item.disableRequested.connect(function() {
                        root.controller.section.enabled = false
                        root.activeTask = ""
                        root.taskPanelVisible = false
                    })
                    item.normalViewRequested.connect(function() {
                        if (viewportLoader.item) viewportLoader.item.alignToSection()
                    })
                    item.borderColorRequested.connect(function(currentColor) {
                        sectionBorderColorDialog.selectedColor = currentColor
                        sectionBorderColorDialog.open()
                    })
                }
            }
        }
    }

    ThemedColorDialog {
        id: sectionBorderColorDialog
        theme: root.theme
        title: qsTr("Section border color")
        selectedColor: root.theme.edge
        onAccepted: if (root.controller)
            root.controller.section.sliceBorderColor = pickedColor.toString()
    }

    FileDialog {
        id: explodedExportDialog
        objectName: "explodedExportDialog"
        title: qsTr("Export exploded assembly")
        fileMode: FileDialog.SaveFile
        nameFilters: [qsTr("STEP assembly (*.step *.stp)"), qsTr("STL mesh (*.stl)"), qsTr("DXF drawing of this view (*.dxf)"),
                      qsTr("SVG drawing of this view (*.svg)"), qsTr("PDF drawing of this view (*.pdf)")]
        defaultSuffix: ["step", "stl", "dxf", "svg", "pdf"][Math.max(0, selectedNameFilter.index)]
        onAccepted: {
            const viewport = viewportLoader.item
            root.controller.exportExplodedAssembly(selectedFile,
                    viewport ? viewport.viewDirection : Qt.vector3d(0, 0, 1),
                    viewport ? viewport.viewUpDirection : Qt.vector3d(0, 1, 0))
        }
    }

    FileDialog {
        id: captureDialog
        title: qsTr("Save inspection capture")
        fileMode: FileDialog.SaveFile
        nameFilters: [qsTr("PNG image (*.png)")]
        defaultSuffix: "png"
        onAccepted: {
            if (viewportLoader.item) viewportLoader.item.captureToFile(selectedFile)
        }
    }
}
