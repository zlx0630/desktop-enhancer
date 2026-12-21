#version 140
#include "colormanagement.glsl"
uniform sampler2D sampler;
uniform vec4 modulation;
// 最小化从 1 走到 0，还原和置前从 0 走到 1。
uniform float openness;
// 窗口纹理含阴影的矩形，坐标相对于整个绘制区域。
uniform vec4 targetRect;
// 图标左沿、面板下沿、图标宽度、面板下方的窗口高度，均相对于绘制区域。
uniform vec4 sourceEdge;
// 窗口底边到面板的距离（以窗口高度为单位）和底边到达图标时的变形进度。
uniform vec2 travel;
in vec2 texcoord0;
out vec4 fragColor;

void main()
{
    // 1. 标题栏先到达图标，底边按四次方跟进。末段放缓，避免最后几帧已经完全收起。
    float t = clamp(1.0 - openness, 0.0, 1.0);
    float span = travel.x;
    float p = t * mix(1.0, travel.y, t * t * t * t);
    float topShift = span * p;
    float bottomShift = (span + 1.0) * p * p * p * p;

    // 2. 从屏幕像素反查原窗口行。先按变形后的上下沿估算，再用牛顿法求解逐行位移。
    float screenY = 1.0 - texcoord0.y;
    float distance = max(screenY - sourceEdge.y, 0.0) / sourceEdge.w;
    float dest = distance - (span - 1.0);
    float row = clamp((dest + topShift) / (1.0 + topShift - bottomShift), 0.0, 1.0);
    for (int i = 0; i < 2; ++i) {
        float weight = 1.0 - row * (1.0 - p);
        float factor = p * weight * weight;
        float shift = (span + row) * factor * weight;
        float slope = 1.0 + factor * (3.0 * (span + row) * (1.0 - p) - weight);
        row = clamp(row - (row - shift - dest) / slope, 0.0, 1.0);
    }

    // 3. 每一行按自己到图标的剩余距离收窄，未被拉动的部分保持原宽。阴影跟随相邻边缘。
    float weight = 1.0 - row * (1.0 - p);
    float shift = (span + row) * p * weight * weight * weight;
    float fold = shift / max(distance + shift, 0.00001);
    float left = mix(targetRect.x, sourceEdge.x, fold);
    float width = mix(targetRect.z, sourceEdge.z, fold);
    float x = (texcoord0.x - left) / width;
    float y = (screenY + shift * sourceEdge.w - targetRect.y) / targetRect.w;
    vec2 uv = vec2(x, y);
    vec2 feather = max(fwidth(uv), vec2(0.00001));
    vec2 alpha = smoothstep(-0.5 * feather, 0.5 * feather, min(uv, 1.0 - uv));
    if (screenY < sourceEdge.y || alpha.x * alpha.y == 0.0) {
        fragColor = vec4(0.0);
        return;
    }

    // 4. 只采样一次，在弯折处保留轻微明暗变化，透明度和色彩转换沿用合成器规则。
    vec2 coord = clamp(vec2(x, 1.0 - y), 0.0, 1.0);
    vec4 color = texture(sampler, coord);
    float side = 2.0 * x - 1.0;
    color.rgb *= 1.0 + fold * (1.0 - fold) * (0.06 - 0.12 * side * side);
    float opacity = smoothstep(0.0, 0.07, openness) * alpha.x * alpha.y;
    fragColor = nitsToDestinationEncoding(sourceEncodingToNitsInDestinationColorspace(color)
        * modulation * opacity);
}
