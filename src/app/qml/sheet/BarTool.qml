import QtQuick
import QtQuick.Controls
import "../inspect"

// One tool of a drawing's bars, the one at its foot and the strip over it: a symbol over its
// name. All have the same symbol size and the same lines for both, and a bar gives its tools one
// width, so that they stand in even steps.
ThemedToolButton {
    id: tool

    property string glyph
    property string hint
    property bool lit: false
    // Its symbol alone.
    property bool bare: false
    property int cell: 52
    // What is drawn instead of a symbol, in the same square.
    property alias symbol: square.data
    readonly property Item symbolPlace: square

    readonly property int symbolSize: 18
    readonly property int symbolMiddle: 14
    readonly property int nameTop: 27

    checked: lit
    checkedFill: theme.viewportToolbarActive
    // The text being typed, or the drawing, keeps the keyboard.
    focusPolicy: Qt.TabFocus
    implicitWidth: cell
    implicitHeight: bare ? 2 * symbolMiddle : 44
    padding: 0
    leftPadding: 0
    rightPadding: 0
    topPadding: 0
    bottomPadding: 0
    Accessible.name: text

    contentItem: Item {
        opacity: tool.enabled ? 1 : 0.45
        Item {
            id: square
            // On whole pixels, or its lines are blurred.
            x: Math.round((parent.width - width) / 2)
            y: tool.symbolMiddle - height / 2
            width: tool.symbolSize
            height: tool.symbolSize
            ToolIcon {
                visible: tool.glyph.length > 0
                anchors.fill: parent
                strokeWidth: 1.25
                name: tool.glyph
                color: tool.lit ? tool.accentFill : tool.subduedForeground
            }
        }
        Label {
            visible: !tool.bare
            y: tool.nameTop
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: tool.text
            color: tool.lit ? tool.foreground : tool.subduedForeground
            font.pixelSize: tool.theme.fontCaption
        }
    }

    ThemedToolTip {
        theme: tool.theme
        text: tool.hint.length > 0 ? tool.hint : tool.text
        visible: tool.hovered && (tool.bare || (tool.hint.length > 0 && !tool.lit))
    }
}
