#version 440

layout(location = 0) in vec4 lineColor;
layout(location = 1) in vec2 across;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float pixelsPerUnit;
    float pixelRatio;
    vec2 screen;
};

void main()
{
    float alpha = lineColor.a * clamp(across.y + 0.5 - abs(across.x), 0.0, 1.0) * qt_Opacity;
    fragColor = vec4(lineColor.rgb * alpha, alpha);
}
