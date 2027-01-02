import QtQuick
import QtQuick.Shapes

// One 20x20 outline glyph from Loupe's tool icon family (1.5 px stroke,
// round joins, per design.md iconography). `name` selects the glyph;
// `color` comes from the hosting control's text color.
Item {
    id: root

    property string name: ""
    property color color: "transparent"
    property real strokeWidth: 1.5

    implicitWidth: 20
    implicitHeight: 20

    // Each entry: s = stroked subpaths, f = solid-filled subpaths,
    // t = translucent tinted region. All in a 20x20 viewbox unless the entry gives
    // its own square box in b.
    readonly property var glyphs: ({
        // The viewport toolbar's set: plain outlines in a 24x24 box, no fills or tints.
        "toolbarFit": {
            b: 24,
            s: "M3 7 V5 A2 2 0 0 1 5 3 H7 M17 3 H19 A2 2 0 0 1 21 5 V7 "
               + "M21 17 V19 A2 2 0 0 1 19 21 H17 M7 21 H5 A2 2 0 0 1 3 19 V17 "
               + "M10.8 12 A1.2 1.2 0 1 0 13.2 12 A1.2 1.2 0 1 0 10.8 12 Z",
            f: "",
            t: ""
        },
        "toolbarIsolate": {
            b: 24,
            s: "M3 12 A9 9 0 1 0 21 12 A9 9 0 1 0 3 12 Z "
               + "M9.5 12 A2.5 2.5 0 1 0 14.5 12 A2.5 2.5 0 1 0 9.5 12 Z",
            f: "",
            t: ""
        },
        "toolbarHide": {
            b: 24,
            s: "M9.9 9.9 A3 3 0 1 0 14.1 14.1 "
               + "M10.7 5.1 A10.4 10.4 0 0 1 12 5 C19 5 22 12 22 12 A13 13 0 0 1 20.3 14.7 "
               + "M6.6 6.6 A13.5 13.5 0 0 0 2 12 C2 12 5 19 12 19 A9.7 9.7 0 0 0 17.4 17.4 "
               + "M2 2 L22 22",
            f: "",
            t: ""
        },
        "toolbarTransparent": {
            b: 24,
            s: "M10 8 H19 A2 2 0 0 1 21 10 V19 A2 2 0 0 1 19 21 H10 A2 2 0 0 1 8 19 V10 A2 2 0 0 1 10 8 Z "
               + "M4 16 A2 2 0 0 1 2 14 V4 A2 2 0 0 1 4 2 H14 A2 2 0 0 1 16 4",
            f: "",
            t: ""
        },
        "toolbarSection": {
            b: 24,
            s: "M5 3 H19 A2 2 0 0 1 21 5 V19 A2 2 0 0 1 19 21 H5 A2 2 0 0 1 3 19 V5 A2 2 0 0 1 5 3 Z "
               + "M3 15 L21 9",
            f: "",
            t: ""
        },
        "toolbarExplode": {
            b: 24,
            s: "M4 3 H8 A1 1 0 0 1 9 4 V8 A1 1 0 0 1 8 9 H4 A1 1 0 0 1 3 8 V4 A1 1 0 0 1 4 3 Z "
               + "M16 3 H20 A1 1 0 0 1 21 4 V8 A1 1 0 0 1 20 9 H16 A1 1 0 0 1 15 8 V4 A1 1 0 0 1 16 3 Z "
               + "M4 15 H8 A1 1 0 0 1 9 16 V20 A1 1 0 0 1 8 21 H4 A1 1 0 0 1 3 20 V16 A1 1 0 0 1 4 15 Z "
               + "M16 15 H20 A1 1 0 0 1 21 16 V20 A1 1 0 0 1 20 21 H16 A1 1 0 0 1 15 20 V16 A1 1 0 0 1 16 15 Z "
               + "M10.5 10.5 L13.5 13.5 M13.5 10.5 L10.5 13.5",
            f: "",
            t: ""
        },
        "toolbarMeasure": {
            b: 24,
            s: "M21.3 15.3 A2.4 2.4 0 0 1 21.3 18.7 L18.7 21.3 A2.4 2.4 0 0 1 15.3 21.3 L2.7 8.7 "
               + "A2.4 2.4 0 0 1 2.7 5.3 L5.3 2.7 A2.4 2.4 0 0 1 8.7 2.7 Z "
               + "M14.5 12.5 L16.5 10.5 M11.5 9.5 L13.5 7.5 M8.5 6.5 L10.5 4.5 M17.5 15.5 L19.5 13.5",
            f: "",
            t: ""
        },
        "toolbarViews": {
            b: 24,
            s: "M12.8 2.2 A2 2 0 0 0 11.2 2.2 L2.6 6.1 A1 1 0 0 0 2.6 7.9 L11.2 11.8 A2 2 0 0 0 12.8 11.8 "
               + "L21.4 7.9 A1 1 0 0 0 21.4 6.1 Z "
               + "M22 17.6 L12.8 21.8 A2 2 0 0 1 11.2 21.8 L2 17.6 "
               + "M22 12.6 L12.8 16.8 A2 2 0 0 1 11.2 16.8 L2 12.6",
            f: "",
            t: ""
        },
        "toolbarCapture": {
            b: 24,
            s: "M14.5 4 H9.5 L7 7 H4 A2 2 0 0 0 2 9 V18 A2 2 0 0 0 4 20 H20 A2 2 0 0 0 22 18 V9 "
               + "A2 2 0 0 0 20 7 H17 Z "
               + "M9 13 A3 3 0 1 0 15 13 A3 3 0 1 0 9 13 Z",
            f: "",
            t: ""
        },
        "fit": {
            s: "M6.5 3 H4.5 Q3 3 3 4.5 V6.5 M13.5 3 H15.5 Q17 3 17 4.5 V6.5 "
               + "M17 13.5 V15.5 Q17 17 15.5 17 H13.5 M3 13.5 V15.5 Q3 17 4.5 17 H6.5",
            f: "M10 8.6 A1.4 1.4 0 1 0 10.01 8.6 Z",
            t: ""
        },
        "isolate": {
            s: "M10 3.2 A6.8 6.8 0 1 0 10.01 3.2 Z",
            f: "M10 7.9 A2.1 2.1 0 1 0 10.01 7.9 Z",
            t: ""
        },
        "hide": {
            s: "M2.6 10 C5.1 5.9 14.9 5.9 17.4 10 C14.9 14.1 5.1 14.1 2.6 10 Z "
               + "M4.6 15.4 L15.4 4.6",
            f: "M10 8 A2 2 0 1 0 10.01 8 Z",
            t: ""
        },
        // "hide" without its strike: shown, for the tree's visibility toggle.
        "eye": {
            s: "M2.6 10 C5.1 5.9 14.9 5.9 17.4 10 C14.9 14.1 5.1 14.1 2.6 10 Z",
            f: "M10 8 A2 2 0 1 0 10.01 8 Z",
            t: ""
        },
        "transparent": {
            s: "M3 3 H12 V12 H3 Z M8 8 H17 V17 H8 Z",
            f: "",
            t: "M8 8 H17 V17 H8 Z"
        },
        "section": {
            s: "M4 4 H16 V16 H4 Z M4 12.5 L16 7.5",
            f: "",
            t: "M4 12.5 L16 7.5 V16 H4 Z"
        },
        "measure": {
            s: "M3.5 13.5 L13.5 3.5 L16.5 6.5 L6.5 16.5 Z "
               + "M6.9 10.1 L8.4 11.6 M9.4 7.6 L10.9 9.1 M11.9 5.1 L13.4 6.6",
            f: "",
            t: ""
        },
        // A block in the middle with its four corners pulled away from it.
        "explode": {
            s: "M2.5 2.5 H6.5 V6.5 H2.5 Z M13.5 2.5 H17.5 V6.5 H13.5 Z "
               + "M2.5 13.5 H6.5 V17.5 H2.5 Z M13.5 13.5 H17.5 V17.5 H13.5 Z "
               + "M8.6 8.6 L7.4 7.4 M11.4 8.6 L12.6 7.4 M8.6 11.4 L7.4 12.6 M11.4 11.4 L12.6 12.6",
            f: "",
            t: "M8.5 8.5 H11.5 V11.5 H8.5 Z"
        },
        // The exploded view's handles, for the panel's legend.
        "handleArrow": {
            s: "M3 10 H14.5 M11 6.2 L15 10 L11 13.8",
            f: "",
            t: ""
        },
        "handleBall": {
            s: "",
            f: "M10 6.4 A3.6 3.6 0 1 0 10.01 6.4 Z",
            t: ""
        },
        "handleRing": {
            // Most of a circle, and an arrowhead growing from the arc's end along its turn.
            s: "M13.00 4.80 A6 6 0 1 1 6.14 5.40 M5.12 8.22 L6.14 5.40 L3.19 5.92",
            f: "",
            t: ""
        },
        // A datum: where the handle sits and turns about.
        "pivot": {
            s: "M10 2.5 V6.8 M10 13.2 V17.5 M2.5 10 H6.8 M13.2 10 H17.5 M10 5.2 A4.8 4.8 0 1 0 10.01 5.2 Z",
            f: "M10 8.6 A1.4 1.4 0 1 0 10.01 8.6 Z",
            t: ""
        },
        // Mice and trackpads for the interaction guide: which button, or the wheel.
        "mouseLeft": {
            s: "M10 2.5 C6.4 2.5 5 4.6 5 7.5 V12.5 C5 15.4 6.8 17.5 10 17.5 C13.2 17.5 15 15.4 15 12.5 V7.5 C15 4.6 13.6 2.5 10 2.5 Z M10 2.5 V8 M5 8 H15",
            f: "M10 2.5 C6.4 2.5 5 4.6 5 7.5 V8 H10 Z",
            t: ""
        },
        "mouseRight": {
            s: "M10 2.5 C6.4 2.5 5 4.6 5 7.5 V12.5 C5 15.4 6.8 17.5 10 17.5 C13.2 17.5 15 15.4 15 12.5 V7.5 C15 4.6 13.6 2.5 10 2.5 Z M10 2.5 V8 M5 8 H15",
            f: "M10 2.5 C13.6 2.5 15 4.6 15 7.5 V8 H10 Z",
            t: ""
        },
        "mouseMiddle": {
            s: "M10 2.5 C6.4 2.5 5 4.6 5 7.5 V12.5 C5 15.4 6.8 17.5 10 17.5 C13.2 17.5 15 15.4 15 12.5 V7.5 C15 4.6 13.6 2.5 10 2.5 Z M5 8 H15",
            f: "M9 3.8 H11 V7 H9 Z",
            t: ""
        },
        "trackpadScroll": {
            s: "M2.5 4.5 H17.5 V15.5 H2.5 Z M10 6.2 V8 M8.8 7 L10 5.8 L11.2 7 M10 12 V13.8 M8.8 12.8 L10 14 L11.2 12.8",
            f: "M7.6 10 A1.3 1.3 0 1 0 7.61 10 Z M12.4 10 A1.3 1.3 0 1 0 12.41 10 Z",
            t: ""
        },
        "trackpadPinch": {
            s: "M2.5 4.5 H17.5 V15.5 H2.5 Z M5.5 7.5 L7.2 9.2 M14.5 12.5 L12.8 10.8",
            f: "M8.2 10 A1.3 1.3 0 1 0 8.21 10 Z M11.8 10 A1.3 1.3 0 1 0 11.81 10 Z",
            t: ""
        },
        "viewCube": {
            s: "M10 2.8 L16.5 6.4 V13.6 L10 17.2 L3.5 13.6 V6.4 Z M3.5 6.4 L10 10 L16.5 6.4 M10 10 V17.2",
            f: "",
            t: "M10 2.8 L16.5 6.4 L10 10 L3.5 6.4 Z"
        },
        // Small chrome glyphs: disclosure, collapse/expand and close.
        "chevronRight": {
            s: "M8 5.5 L12.5 10 L8 14.5",
            f: "",
            t: ""
        },
        "chevronDown": {
            s: "M5.5 8 L10 12.5 L14.5 8",
            f: "",
            t: ""
        },
        "chevronUp": {
            s: "M5.5 12 L10 7.5 L14.5 12",
            f: "",
            t: ""
        },
        // An arrow down onto a tray: a newer version to fetch.
        "download": {
            s: "M10 3.5 V12 M6.5 8.6 L10 12.1 L13.5 8.6 M4.5 15.5 H15.5",
            f: "",
            t: ""
        },
        "check": {
            s: "M4.8 10.4 L8.4 14 L15.2 6.6",
            f: "",
            t: ""
        },
        // A circle with a mark: something went wrong.
        "alert": {
            s: "M10 3 A7 7 0 1 0 10.01 3 Z M10 6.4 V10.8",
            f: "M10 12.6 A1 1 0 1 0 10.01 12.6 Z",
            t: ""
        },
        // The colour theme: follow the system (a display), light (a sun), dark (a moon).
        "themeSystem": {
            s: "M3 4.5 H17 V13.5 H3 Z M7 16.5 H13 M10 13.5 V16.5",
            f: "",
            t: "M10 4.5 H17 V13.5 H10 Z"
        },
        "themeLight": {
            s: "M10 6.8 A3.2 3.2 0 1 0 10.01 6.8 Z M15.30 10.00 L17.20 10.00 M13.75 13.75 L15.09 15.09 M10.00 15.30 L10.00 17.20 M6.25 13.75 L4.91 15.09 M4.70 10.00 L2.80 10.00 M6.25 6.25 L4.91 4.91 M10.00 4.70 L10.00 2.80 M13.75 6.25 L15.09 4.91",
            f: "",
            t: ""
        },
        "themeDark": {
            s: "M15.6 12.4 A6.4 6.4 0 1 1 7.6 3.9 A5.1 5.1 0 0 0 15.6 12.4 Z",
            f: "",
            t: ""
        },
        // Tabs: a window with two tabs along its top, the first in front.
        "tabs": {
            s: "M3 7.5 H17 V16 H3 Z M3 7.5 V4.5 H9 V7.5 M9 7.5 V4.5 H14.5 V7.5",
            f: "",
            t: "M3 4.5 H9 V7.5 H3 Z"
        },
        // Saved views: two snapshots, one behind the other.
        "views": {
            s: "M3 7 H14 V16.5 H3 Z M6 7 V4 H17 V13.5 H14",
            f: "",
            t: "M3 7 H14 V16.5 H3 Z"
        },
        // Rename: a pencil.
        "rename": {
            s: "M4.5 15.5 L5.2 12.4 L12.9 4.7 Q13.6 4 14.3 4.7 L15.3 5.7 Q16 6.4 15.3 7.1 L7.6 14.8 Z M11.6 6 L14 8.4",
            f: "",
            t: ""
        },
        // Add: a plus.
        "add": {
            s: "M10 4.5 V15.5 M4.5 10 H15.5",
            f: "",
            t: ""
        },
        // A drag grip: two columns of three dots.
        "grip": {
            s: "",
            f: "M8 5.2 A1.2 1.2 0 1 0 8.01 5.2 Z M12 5.2 A1.2 1.2 0 1 0 12.01 5.2 Z M8 8.8 A1.2 1.2 0 1 0 8.01 8.8 Z M12 8.8 A1.2 1.2 0 1 0 12.01 8.8 Z M8 12.4 A1.2 1.2 0 1 0 8.01 12.4 Z M12 12.4 A1.2 1.2 0 1 0 12.01 12.4 Z",
            t: ""
        },
        "expandAll": {
            s: "M6 5.5 L10 9.5 L14 5.5 M6 10.5 L10 14.5 L14 10.5",
            f: "",
            t: ""
        },
        "collapseAll": {
            s: "M6 9.5 L10 5.5 L14 9.5 M6 14.5 L10 10.5 L14 14.5",
            f: "",
            t: ""
        },
        "close": {
            s: "M6 6 L14 14 M14 6 L6 14",
            f: "",
            t: ""
        },
        // Measure modes. Two picks, then one, then the whole part.
        // An arrow pointer: take what is clicked.
        "pointer": {
            s: "M5 3 L15.5 10.2 L10.8 11.2 L13.4 16.2 L11.2 17.3 L8.7 12.3 L5.4 15.6 Z",
            f: "",
            t: ""
        },
        "measurePoints": {
            s: "M5.6 14.4 L14.4 5.6",
            f: "M4 14.2 A1.8 1.8 0 1 0 4.01 14.2 Z M16 2.2 A1.8 1.8 0 1 0 16.01 2.2 Z",
            t: ""
        },
        "measureSurfaces": {
            s: "M3 4.5 H17 M3 15.5 H17 M10 7 V13 M8.2 8.8 L10 7 L11.8 8.8 M8.2 11.2 L10 13 L11.8 11.2",
            f: "",
            t: ""
        },
        "measureAngle": {
            s: "M3.5 16 H16.5 M3.5 16 L12.5 4.5 M9.5 16 A6 6 0 0 0 7.2 11.3",
            f: "",
            t: ""
        },
        "measureEdge": {
            s: "M4.5 15.5 L15.5 4.5 M2.8 13.8 L6.2 17.2 M13.8 2.8 L17.2 6.2",
            f: "",
            t: ""
        },
        "measureRadius": {
            s: "M10 3 A7 7 0 1 0 10.01 3 Z M10 10 L15 5",
            f: "M10 8.8 A1.2 1.2 0 1 0 10.01 8.8 Z",
            t: ""
        },
        "measureArea": {
            s: "M4 4 H16 V16 H4 Z",
            f: "",
            t: "M4 4 H16 V16 H4 Z"
        },
        "measureVolume": {
            s: "M10 2.8 L16.5 6.4 V13.6 L10 17.2 L3.5 13.6 V6.4 Z M3.5 6.4 L10 10 L16.5 6.4 M10 10 V17.2",
            f: "",
            t: "M3.5 6.4 L10 10 V17.2 L3.5 13.6 Z"
        },
        "measureBounds": {
            s: "M3 7 V3 H7 M13 3 H17 V7 M17 13 V17 H13 M7 17 H3 V13 M7.5 7.5 H12.5 V12.5 H7.5 Z",
            f: "",
            t: ""
        },
        // Pin: a pushpin, for keeping a measurement in the view.
        "pin": {
            s: "M7.5 3.5 H12.5 L12 8 L14.5 11 H5.5 L8 8 Z M10 11 V16.5",
            f: "",
            t: ""
        },
        // Copy: two sheets.
        "copy": {
            s: "M7.5 7.5 H16 V16 H7.5 Z M4 12.5 V4 H12.5",
            f: "",
            t: ""
        },
        // Save over: a circling arrow, for updating a saved entry with what is there now.
        "saveOver": {
            s: "M15.6 8.2 A6 6 0 1 0 15.8 12.4 M16 4.2 V8.4 H11.8",
            f: "",
            t: ""
        },
        // A coordinate system's planes, as the viewport shows them: X right, Y up, Z towards you.
        "planeYZ": { b: 24, s: "M12 13 V3 M12 13 L20.7 18 M12 13 L3.3 18 M3.3 18 V8 L12 3", f: "", t: "M12 13 L3.3 18 V8 L12 3 Z" },
        "planeZX": { b: 24, s: "M12 13 V3 M12 13 L20.7 18 M12 13 L3.3 18 M20.7 18 L12 23 L3.3 18", f: "", t: "M12 13 L20.7 18 L12 23 L3.3 18 Z" },
        "planeXY": { b: 24, s: "M12 13 V3 M12 13 L20.7 18 M12 13 L3.3 18 M20.7 18 V8 L12 3", f: "", t: "M12 13 L20.7 18 V8 L12 3 Z" },
        // A plane on a solid: take it from the model.
        "planeFace": {
            b: 24,
            s: "M12 3 L20 7.5 V16.5 L12 21 L4 16.5 V7.5 Z M4 7.5 L12 12 L20 7.5 M12 12 V21",
            f: "",
            t: "M12 3 L20 7.5 L12 12 L4 7.5 Z"
        },
        // Look square at a plane.
        "viewSquare": {
            b: 24,
            s: "M5 4 H19 V14 H5 Z M12 22 V17.2 M9.6 19.4 L12 17 L14.4 19.4",
            f: "M12 7.8 A1.2 1.2 0 1 0 12.01 7.8 Z",
            t: "M5 4 H19 V14 H5 Z"
        },
        // The other side of a cut: two halves and the way across.
        "flip": {
            b: 24,
            s: "M12 3 V21 M9 7 L4 12 L9 17 Z M15 7 L20 12 L15 17 Z",
            f: "",
            t: "M15 7 L20 12 L15 17 Z"
        },
        // The other way along a line.
        "reverse": {
            b: 24,
            s: "M4 9 H20 M16 5 L20 9 L16 13 M20 16 H4 M8 12.5 L4 16 L8 19.5",
            f: "",
            t: ""
        },
        "sectionOff": {
            b: 24,
            s: "M9 3 H19 A2 2 0 0 1 21 5 V15 M19.5 20.7 L19 21 H5 A2 2 0 0 1 3 19 V5 L3.3 4.5 M2.5 2.5 L21.5 21.5",
            f: "",
            t: ""
        },
        // A part's coordinate system taken over.
        "matchAxes": {
            b: 24,
            s: "M8 15 V4 M8 15 L19 15 M8 15 L3 20 M5.8 6.2 L8 4 L10.2 6.2 M16.8 12.8 L19 15 L16.8 17.2",
            f: "M8 13.4 A1.6 1.6 0 1 0 8.01 13.4 Z",
            t: ""
        },
        // Editing a drawing: lines and marks as they come out.
        "toolbarEdit": { b: 24, s: "M3 21 L4.1 16.3 L16.8 3.6 A2.1 2.1 0 0 1 19.8 3.6 L20.4 4.2 A2.1 2.1 0 0 1 20.4 7.2 L7.7 19.9 Z M14.5 5.9 L18.1 9.5", f: "", t: "" },
        "editSelect": { b: 24, s: "M5 4 L19.5 11 L13 13.2 L10.6 20 Z", f: "", t: "" },
        "editDimension": { b: 24, s: "M4 5 V19 M20 5 V19 M5 12 H19 M8 9 L5 12 L8 15 M16 9 L19 12 L16 15", f: "", t: "" },
        "editText": { b: 24, s: "M5 7 V5 H19 V7 M12 5 V19 M9 19 H15", f: "", t: "" },
        "editArrow": { b: 24, s: "M19 5 L5.5 18.5 M5 12 V19 H12", f: "", t: "" },
        "editLine": { b: 24, s: "M5 19 L19 5", f: "M5 17.2 A1.8 1.8 0 1 0 5.01 17.2 Z M19 3.2 A1.8 1.8 0 1 0 19.01 3.2 Z", t: "" },
        "editRectangle": { b: 24, s: "M4 6 H20 V18 H4 Z", f: "", t: "" },
        "editCircle": { b: 24, s: "M12 4 A8 8 0 1 0 12.01 4 Z", f: "", t: "" },
        "styleLetter": { b: 24, s: "M4.5 20 L12 4 L19.5 20 M7.3 14.5 H16.7", f: "", t: "" },
        "styleSmaller": { b: 24, s: "M7.5 17 L12 7.5 L16.5 17 M9 13.8 H15", f: "", t: "" },
        "styleLarger": { b: 24, s: "M5 19 L12 4.5 L19 19 M7.4 14 H16.6", f: "", t: "" },
        "styleBold": { b: 24, s: "M7 5 H12.5 A3.4 3.4 0 0 1 12.5 11.8 H7 Z M7 11.8 H13.4 A3.6 3.6 0 0 1 13.4 19 H7 Z M8.4 5 V19", f: "", t: "" },
        "styleItalic": { b: 24, s: "M10.2 5 H17.2 M6.8 19 H13.8 M13.7 5 L10.3 19", f: "", t: "" },
        "styleCurve": { b: 24, s: "M5 18 C5 6 19 18 19 6", f: "M5 16.2 A1.8 1.8 0 1 0 5.01 16.2 Z M19 4.2 A1.8 1.8 0 1 0 19.01 4.2 Z", t: "" },
        "styleMore": { b: 24, s: "", f: "M5.5 10.3 A1.7 1.7 0 1 0 5.51 10.3 Z M12 10.3 A1.7 1.7 0 1 0 12.01 10.3 Z M18.5 10.3 A1.7 1.7 0 1 0 18.51 10.3 Z", t: "" },
        "styleLeft": { b: 24, s: "M4 6 H20 M4 12 H14 M4 18 H17", f: "", t: "" },
        "styleCentre": { b: 24, s: "M4 6 H20 M7 12 H17 M5.5 18 H18.5", f: "", t: "" },
        "styleRight": { b: 24, s: "M4 6 H20 M10 12 H20 M7 18 H20", f: "", t: "" },
        "styleTurn": { b: 24, s: "M20 12 A8 8 0 1 1 17.66 6.34 L20 8.7 M20 3.7 V8.7 H15", f: "", t: "" },
        "end-none": { b: 24, s: "M3 12 H21", f: "", t: "" },
        "end-arrow": { b: 24, s: "M10 12 H21", f: "M2.5 12 L11.5 7 V17 Z", t: "" },
        "end-open": { b: 24, s: "M3 12 H21 M9 6 L3 12 L9 18", f: "", t: "" },
        "end-dot": { b: 24, s: "M7 12 H21", f: "M6.5 8 A4 4 0 1 0 6.51 8 Z", t: "" },
        "end-ring": { b: 24, s: "M10.5 12 H21 M6.5 8 A4 4 0 1 0 6.51 8 Z", f: "", t: "" },
        "end-square": { b: 24, s: "M7 12 H21", f: "M3 8 H11 V16 H3 Z", t: "" },
        "end-diamond": { b: 24, s: "M7 12 H21", f: "M2 12 L7 7 L12 12 L7 17 Z", t: "" },
        "end-bar": { b: 24, s: "M4 6 V18 M4 12 H21", f: "", t: "" },
        "editUndo": { b: 24, s: "M8 5 L4 9 L8 13 M4 9 H14.5 A5 5 0 0 1 14.5 19 H9", f: "", t: "" },
        "editRedo": { b: 24, s: "M16 5 L20 9 L16 13 M20 9 H9.5 A5 5 0 0 0 9.5 19 H15", f: "", t: "" },
        "editRemove": { b: 24, s: "M4 7 H20 M9 7 V4.5 H15 V7 M6.5 7 L7.5 20 H16.5 L17.5 7 M10.3 11 V16 M13.7 11 V16", f: "", t: "" },
        "editOriginal": { b: 24, s: "M6.5 3.5 H13.5 L17.5 7.5 V20.5 H6.5 Z M13.5 3.5 V7.5 H17.5", f: "", t: "" },
        "editDone": { b: 24, s: "M4.5 12.5 L9.5 17.5 L19.5 7", f: "", t: "" },
        "capture": {
            s: "M3 7.5 H6.2 L7.7 5.5 H12.3 L13.8 7.5 H17 V15.5 H3 Z",
            f: "",
            t: "M10 8.9 A2.7 2.7 0 1 0 10.01 8.9 Z"
        }
    })

    readonly property var glyph: glyphs[name] !== undefined ? glyphs[name] : { s: "", f: "", t: "" }
    readonly property real box: glyph.b !== undefined ? glyph.b : 20

    // Drawn in its box and scaled to the item's size, the stroke kept at its width.
    readonly property real drawScale: Math.max(0.01, Math.min(width, height) / box)

    Shape {
        width: root.box
        height: root.box
        x: (root.width - root.box * root.drawScale) / 2
        y: (root.height - root.box * root.drawScale) / 2
        transform: Scale { xScale: root.drawScale; yScale: root.drawScale }
        preferredRendererType: Shape.CurveRenderer

        ShapePath {
            strokeColor: root.color
            strokeWidth: root.strokeWidth / root.drawScale
            fillColor: "transparent"
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: root.glyph.s }
        }

        ShapePath {
            strokeColor: "transparent"
            fillColor: root.color
            PathSvg { path: root.glyph.f }
        }

        ShapePath {
            strokeColor: "transparent"
            fillColor: Qt.rgba(root.color.r, root.color.g, root.color.b, 0.3)
            PathSvg { path: root.glyph.t }
        }
    }
}
