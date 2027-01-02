import QtQuick
import QtQuick.Dialogs

FileDialog {
    id: root
    // Where the chosen file goes is the window's call: an empty tab, or a new one.
    signal stepFileChosen(url file)
    title: qsTr("Open")
    nameFilters: [qsTr("All Loupe files (*.step *.stp *.dxf *.dwg)"), qsTr("STEP files (*.step *.stp)"), qsTr("Drawings (*.dxf *.dwg)")]
    onAccepted: stepFileChosen(selectedFile)
}
