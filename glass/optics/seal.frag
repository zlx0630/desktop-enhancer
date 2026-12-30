// SPDX-License-Identifier: GPL-3.0-or-later
// 仅用于 Rime 切换提示。复用输入面板的背景纹理和 HDR 参考白。
#include "colormanagement.glsl"
#include "saturation.glsl"

in vec2 texcoord0;
out vec4 fragColor;
uniform vec4 modulation;
uniform sampler2D letters;
uniform sampler2D backdrop;
uniform vec4 windowBox;
uniform vec2 sampleScale;
uniform float referenceWhite;
uniform float lumaThreshold;
uniform vec3 accent;
// 模式、耳高、右上圆角半径和退出透明度。
uniform vec4 sealShape;
// 流光位置或合拢进度，流光强度。
uniform vec2 sealLight;
// 入场微弹缩放比例。
uniform float sealScale;

/**
 * @param p 相对于线段起点的逻辑坐标
 * @param v 线段向量，长度非零
 * @return 到圆头线段中心线的距离
 */
float segment(vec2 p, vec2 v) {
    return length(p - v * clamp(dot(p, v) / dot(v, v), 0.0, 1.0));
}

/**
 * @param p 提示内的逻辑坐标
 * @return 对称双峰印记的覆盖率，最高点始终位于右上圆角内侧
 */
float signature(vec2 p) {
    vec2 q = vec2(abs(p.x - 31.15), 8.95 - p.y);
    float h = sealShape.y;
    vec2 a = vec2(4.9, 0.0), b = vec2(4.26, h * 0.92);
    vec2 c = vec2(3.87, h * 0.94), d = vec2(1.58, h * 0.33);
    float dist = min(segment(q - a, b - a), segment(q - b, c - b));
    dist = min(dist, segment(q - c, d - c));
    dist = min(dist, segment(q - d, vec2(-1.58, 0.04 * h)));
    return 1.0 - smoothstep(0.04, 1.01, dist);
}

/**
 * @param p 以提示中心为原点的逻辑坐标
 * @param rim 离内侧高光线的距离
 * @param mark 随明暗调整后的壁纸色
 * @param tone 流光色
 * @param base 带反光的玻璃底色
 * @return 当前模式的流光、锁定细框和指示灯叠色
 */
vec3 illuminate(vec2 p, float rim, vec3 mark, vec3 tone, vec3 base) {
    float angle = atan(p.y, p.x) / 6.2831853;
    vec3 hot = mix(tone, vec3(1.0), 0.72);
    float halo = exp(-rim * 0.55);
    if (sealShape.x == 3.0) {
        // 1. 大写锁定时，顶边的两束光沿左右两侧合拢，保留稳定细框。
        float progress = sealLight.x;
        float tip = 0.045 + 0.451 * progress;
        float distance = abs(fract(angle + 0.75) - 0.5);
        float joined = max(progress, 1.0 - smoothstep(tip - 0.038, tip, distance));
        float edge = 1.0 - smoothstep(0.04, 1.08, rim);
        base = mix(base, mark, 0.30 * (1.0 - smoothstep(0.33, 1.33, rim)));
        base = mix(base, hot, (0.47 + 0.53 * joined) * edge + 0.12 * halo * (1.0 - edge));
        // 2. 第一帧就点亮 A 下方的灯。灯芯两侧保留壁纸色，浅底上也能看清。
        float led = segment(p - vec2(-4.7, 13.9), vec2(9.4, 0.0));
        base = mix(base, mark, 0.42 * exp(-0.48 * led));
        base = mix(base, mark, 0.78 * (1.0 - smoothstep(0.83, 1.79, led)));
        base = mix(base, hot, 1.0 - smoothstep(0.4, 1.4, led));
        return mix(base, vec3(1.0), 1.0 - smoothstep(0.0, 0.75, led));
    }
    // 3. 中英文只在边缘扫过一次，光尾跨过角度原点时保持连续。
    bool cn = sealShape.x == 1.0;
    float tail = fract(sealLight.x - angle);
    float light = (1.0 - smoothstep(0.018, cn ? 0.39 : 0.24, tail))
                * smoothstep(0.0, 0.018, tail) * sealLight.y;
    float edge = 1.0 - smoothstep(cn ? 0.52 : 0.24, cn ? 1.52 : 1.24, rim);
    vec3 color = cn ? mix(hot, tone, smoothstep(0.018, 0.075, tail)) : vec3(1.0);
    return mix(base, color, light * (edge + 0.49 * halo * (1.0 - edge)));
}

void main() {
    // 1. 整个输入表面只有 44×44 的圆角内框可见，原生文字、阴影区不再参与着色。
    vec2 pixel = windowBox.xy + vec2(texcoord0.x, 1.0 - texcoord0.y) * windowBox.zw;
    vec2 p = (pixel - 22.0) / max(0.5, sealScale);
    vec2 sp = p + 22.0;
    float radius = p.x > 0.0 && p.y < 0.0 ? sealShape.z : 12.0;
    vec2 q = abs(p) - 22.0 + radius;
    float depth = radius - length(max(q, vec2(0.0))) - min(max(q.x, q.y), 0.0);
    if (depth < -0.5 || sealShape.w <= 0.0) discard;

    // 2. 整个字形和印记共用中心四点的光照，避免一半黑一半白。
    vec2 uv = vec2(22.0 * sampleScale.x, 1.0 - 22.0 * sampleScale.y);
    vec2 delta = 7.0 * sampleScale;
    vec3 under = (textureLod(backdrop, uv + delta, 0.0).rgb + textureLod(backdrop, uv - delta, 0.0).rgb
                + textureLod(backdrop, uv + vec2(delta.x, -delta.y), 0.0).rgb
                + textureLod(backdrop, uv - vec2(delta.x, -delta.y), 0.0).rgb) * 0.25;
    bool light = dot(under * under, vec3(0.2126, 0.7152, 0.0722)) > lumaThreshold;
    vec3 sky = any(greaterThan(accent, vec3(0.0))) ? accent : vec3(0.28, 0.32, 0.34);
    // 语义微区分：中文保持壁纸主色；英文偏冷银白；大写锁定混入暖琥珀警示调。
    if (sealShape.x == 2.0) sky = mix(sky, vec3(0.76, 0.88, 1.0), 0.52);
    vec3 ink = light ? vec3(0.083, 0.091, 0.11) : vec3(0.97, 0.985, 1.0);
    vec3 mark = mix(sky, ink, light ? 0.24 : 0.68);
    vec3 tone = mix(sky, vec3(1.0), light ? 0.12 : 0.50);
    if (sealShape.x == 3.0) {
        vec3 amber = vec3(1.0, 0.68, 0.34);
        mark = mix(mark, amber, 0.58);
        tone = mix(tone, amber, 0.68);
    }
    vec3 tint = light ? vec3(0.96, 0.98, 1.0) : vec3(0.08, 0.10, 0.10);
    vec3 base = mix(clamp(under / referenceWhite, 0.0, 1.0), tint, light ? 0.52 : 0.56);
    base = mix(base, sky, 0.14);
    base = mix(base, vec3(1.0), 0.28 * (1.0 - smoothstep(0.0, 13.0, sp.y)));
    base = mix(base, tone, 0.17 * smoothstep(30.0, 44.0, sp.y));
    base = illuminate(p, abs(depth - 0.85), mark, tone, base);

    // 3. 字形取自当前桌面字体的独立覆盖率，抗锯齿边缘与玻璃一起预乘。
    float signInk = 0.82 * signature(sp);
    vec2 glyph = vec2((sealShape.x - 1.0 + sp.x / 44.0) / 3.0, sp.y / 44.0);
    float stroke = textureLod(letters, glyph, 0.0).a;
    float alpha = light ? 0.69 : 0.77;
    vec4 color = mix(vec4(base * alpha, alpha), vec4(mark, 1.0), signInk);
    color = mix(color, vec4(ink, 1.0), stroke);
    color *= smoothstep(-0.50, 0.50, depth) * sealShape.w;
    vec4 nits = sourceEncodingToNitsInDestinationColorspace(color);
    fragColor = nitsToDestinationEncoding(adjustSaturation(nits) * modulation);
}
