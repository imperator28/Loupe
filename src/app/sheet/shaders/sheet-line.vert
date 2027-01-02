#version 440

// A drawing's lines are kept in its own units and widened here to a width on screen, so they
// stay as thin and sharp at any zoom without being built again.
layout(location = 0) in vec2 position;
layout(location = 1) in vec2 along;  // the line's direction; zero in a filled shape
layout(location = 2) in vec2 corner; // across the line, and along it: -1 or 1
layout(location = 3) in vec2 width;  // in pixels, and in drawing units; the wider one counts
layout(location = 4) in vec4 color;

layout(location = 0) out vec4 lineColor;
layout(location = 1) out vec2 across; // from the middle of the line, and half its width

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float pixelsPerUnit; // pixels of the screen, not of the interface
    float pixelRatio;
    vec2 screen; // its size, in its pixels
};

void main()
{
    float halfWidth = max(width.x * pixelRatio, width.y * pixelsPerUnit) * 0.5;
    bool line = along.x != 0.0 || along.y != 0.0;
    // Lines straight across or up the screen, most of a drawing, cover whole pixels: between
    // two they would be a wider, paler blur.
    bool flat_ = line && abs(along.y) < 1e-6;
    bool up = line && abs(along.x) < 1e-6;
    if (flat_ || up) halfWidth = max(1.0, floor(halfWidth * 2.0 + 0.5)) * 0.5;
    vec2 offset = (vec2(-along.y, along.x) * corner.x * (halfWidth + 1.0) + along * corner.y * halfWidth) / pixelsPerUnit;
    gl_Position = qt_Matrix * vec4(position + offset, 0.0, 1.0);
    if (flat_ || up) {
        vec4 middle = qt_Matrix * vec4(position, 0.0, 1.0);
        vec2 pixel = (middle.xy / middle.w * 0.5 + 0.5) * screen;
        vec2 snapped = floor(pixel + 0.5 - fract(halfWidth)) + fract(halfWidth);
        vec2 move = (snapped - pixel) / screen * 2.0 * middle.w;
        if (flat_) gl_Position.y += move.y;
        else gl_Position.x += move.x;
    }
    lineColor = color;
    across = line ? vec2(corner.x * (halfWidth + 1.0), halfWidth) : vec2(0.0, 1.0);
}
