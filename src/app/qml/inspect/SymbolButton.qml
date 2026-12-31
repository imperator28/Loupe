import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// A button with one of ToolIcon's symbols over its name, for a row of actions or choices.
// Rows of them share their width evenly.
ThemedButton {
    id: control

    property string glyph: ""
    // The symbol's colour when it stands for something with a colour of its own, as an axis.
    property color tint: selectedAppearance ? accentFill : subduedForeground
    property string hint: ""

    Layout.fillWidth: true
    Layout.preferredWidth: 1
    implicitHeight: 52
    leftPadding: 2
    rightPadding: 2

    contentItem: Item {
        opacity: control.enabled ? 1 : 0.45
        Column {
            anchors.centerIn: parent
            width: parent.width
            spacing: 3
            ToolIcon {
                anchors.horizontalCenter: parent.horizontalCenter
                width: 22
                height: 22
                name: control.glyph
                color: control.tint
            }
            Label {
                width: parent.width
                text: control.text
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideRight
                color: control.foreground
                font.pixelSize: control.theme ? control.theme.fontCaption : 11
            }
        }
    }
    ThemedToolTip {
        theme: control.theme
        text: control.hint
        visible: control.hovered && control.hint.length > 0
    }
}
