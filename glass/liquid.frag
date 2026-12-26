#version 440

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    // 绘制框在取样区域中的左上角和尺寸
    vec4 area;
    // 取样尺寸、圆角半径、折射带宽
    vec4 rim;
} ubuf;
layout(binding = 1) uniform sampler2D wallpaper;

void main()
{
    // 1. 按圆角矩形的最近边求法线。中间的底色和文字不参与取样。
    vec2 size = ubuf.area.zw;
    vec2 p = qt_TexCoord0 * size;
    float r = min(ubuf.rim.z, min(size.x, size.y) * 0.5);
    vec2 offset = clamp(p, vec2(r), size - r) - p;
    float dist = length(offset);
    float depth = r - dist;
    float width = min(ubuf.rim.w, r);
    if (depth < 0.0 || depth >= width) discard;

    // 2. 只有壁纸回退路径需要自行柔化取色。四个双线性采样共用同一中心，位移与合成器保持一致。
    vec2 inward = offset / max(dist, 0.001);
    float weight = 1.0 - smoothstep(0.0, width, depth);
    vec2 sampleAt = ubuf.area.xy + p + inward * (0.4 * width * weight);
    vec2 texel = 1.0 / max(ubuf.rim.xy, vec2(1.0));
    vec2 uv = sampleAt * texel;
    vec2 tap = texel * 1.2;
    vec3 light = 0.25 * (texture(wallpaper, uv + tap).rgb + texture(wallpaper, uv - tap).rgb
                       + texture(wallpaper, uv + vec2(tap.x, -tap.y)).rgb
                       + texture(wallpaper, uv + vec2(-tap.x, tap.y)).rgb);

    // 3. 与合成器一致，沿边缘淡入淡出壁纸原色，避免额外的白色亮边。
    float alpha = ubuf.qt_Opacity * smoothstep(0.0, 1.3, depth) * weight * 0.16;
    fragColor = vec4(light * alpha, alpha);
}
