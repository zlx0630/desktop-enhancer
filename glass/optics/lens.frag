// 中心和弧边只读系统模糊后的同一张底图。valid 使用逻辑像素，ambient 使用纹理像素。
uniform sampler2D backdrop;
uniform vec2 texel;
uniform vec4 valid;
uniform vec4 ambient;
uniform vec4 box;
uniform float refractionWidth;
uniform float cornerRadius;
// 只处理分段顶栏。弹窗和输入法保留自己的遮罩与折射。
uniform float capHalfPixel;
// 输入状态印章的右上圆角。普通玻璃为零，只需要叠加边缘折射。
uniform float sealRadius;
uniform float sealScale;
uniform float panelFocus;
uniform float opacity;
uniform float white;
in vec2 pixel;
out vec4 fragColor;

void main() {
    // 1. 圆角的有符号距离决定弧面方向和厚度，胶囊间隙完全透出原画。
    vec2 halfBox = box.zw * 0.5;
    vec2 p = pixel - box.xy - halfBox;
    if (sealRadius > 0.0) p /= max(0.5, sealScale);
    float radius = min(min(halfBox.x, halfBox.y), cornerRadius);
    if (sealRadius > 0.0 && p.x > 0.0 && p.y < 0.0) radius = sealRadius;
    vec2 q = abs(p) - halfBox + radius;
    vec2 corner = max(q, 0.0);
    float arc = length(corner);
    float distanceToRim = radius - arc - min(max(q.x, q.y), 0.0);
    // 顶栏圆角外侧也要保留半像素。直边与原有 Qt 渐变保持一致。
    float cap = capHalfPixel > 0.0 ? smoothstep(-2.0, 0.0, q.x) : 0.0;
    if (distanceToRim <= -capHalfPixel) discard;

    // 2. smoothstep 最大斜率为 1.5，位移取带宽的 40%，采样深度始终递增，避免边缘翻折。
    float band = min(radius, refractionWidth);
    float edge = band > 0.0 ? 1.0 - smoothstep(0.0, band, distanceToRim) : 0.0;
    if (edge <= 0.0 && sealRadius <= 0.0) discard;
    vec2 normal = sign(p) * corner / max(arc, 0.001);
    // 半分辨率底图的最外圈可能混有清晰壁纸，圆角从玻璃内部取色后再过渡到原折射。
    float blend = cap * (1.0 - smoothstep(1.1, 3.5, distanceToRim));
    float offset = 0.4 * band * edge;
    offset = mix(offset, max(offset, min(3.0, radius) - distanceToRim), blend);
    vec2 source = pixel - normal * offset;
    // 状态框比原生单行遮罩略高，上下只取遮罩内的模糊色。
    if (sealRadius > 0.0) source = clamp(source, vec2(4.0), box.zw - 4.0);

    // 3. 在玻璃分段和本次重绘范围内各留半个纹素，防止线性过滤带入相邻间隙的颜色。
    vec2 lo = max(box.xy, valid.xy);
    vec2 hi = min(box.xy + box.zw, valid.xy + valid.zw);
    vec2 inset = 0.5 * min(hi - lo, valid.zw / ambient.zw);
    vec3 light;
    if (sealRadius > 0.0) {
        vec2 unit = (clamp(source, lo + inset, hi - inset) - valid.xy) / valid.zw;
        vec2 uv = (ambient.xy + unit * ambient.zw) * texel;
        light = texture(backdrop, vec2(uv.x, 1.0 - uv.y)).rgb;
    } else {
        // 棱镜微色散与曲面菲涅尔亮边仅在内收区域生效，最外圈抗锯齿带保持纯平滑底图，避免 1× 低分屏圆弧出现白点毛边。
        float innerMask = smoothstep(0.35, 1.35, distanceToRim);
        float spread = 2.4 * edge * edge * innerMask;
        vec2 sR = clamp(source - normal * spread, lo + inset, hi - inset);
        vec2 sG = clamp(source, lo + inset, hi - inset);
        vec2 sB = clamp(source + normal * spread, lo + inset, hi - inset);
        vec2 uvR = (ambient.xy + ((sR - valid.xy) / valid.zw) * ambient.zw) * texel;
        vec2 uvG = (ambient.xy + ((sG - valid.xy) / valid.zw) * ambient.zw) * texel;
        vec2 uvB = (ambient.xy + ((sB - valid.xy) / valid.zw) * ambient.zw) * texel;
        light = vec3(
            texture(backdrop, vec2(uvR.x, 1.0 - uvR.y)).r,
            texture(backdrop, vec2(uvG.x, 1.0 - uvG.y)).g,
            texture(backdrop, vec2(uvB.x, 1.0 - uvB.y)).b
        );
        // 柔和内收菲涅尔高光带（峰值约 1.5px 内侧、羽化宽 >2px）+ 顶栏下沿环境溢光（按参考白归一化）。
        float rimLine = smoothstep(0.45, 1.65, distanceToRim) * (1.0 - smoothstep(1.35, 3.6, distanceToRim));
        float topCatch = clamp(-normal.y * 0.65 + abs(normal.x) * 0.28 + 0.32, 0.14, 1.0);
        float bottomCatch = clamp(normal.y * 0.60 + 0.12, 0.0, 0.72);
        float focusGlow = clamp(panelFocus * panelFocus, 0.35, 1.0);
        light += vec3(white) * (0.18 * rimLine * topCatch + 0.08 * edge * edge * topCatch * innerMask) * focusGlow;
        if (capHalfPixel > 0.0 && p.y > 0.0) {
            vec2 sSpill = clamp(vec2(pixel.x, box.y + box.w - 1.0), lo + inset, hi - inset);
            vec2 uvSpill = (ambient.xy + ((sSpill - valid.xy) / valid.zw) * ambient.zw) * texel;
            vec3 spill = texture(backdrop, vec2(uvSpill.x, 1.0 - uvSpill.y)).rgb;
            light += (spill * 0.16 + vec3(white) * 0.06) * rimLine * bottomCatch * focusGlow;
        }
        float a = max(0.64 * edge, 0.72 * rimLine) * opacity * smoothstep(0.0, 1.25, distanceToRim);
        if (blend > 0.0) a = mix(a, opacity * smoothstep(-capHalfPixel, capHalfPixel + 0.35, distanceToRim), blend);
        fragColor = vec4(light * a, a);
        return;
    }

    // 4. 输入状态印章保留原有合成透明度。
    float a = opacity * smoothstep(0.0, 1.15, distanceToRim);
    // 在整数遮罩开始前完成覆盖，让模糊与原画按真实圆弧平滑交接。
    if (blend > 0.0) a = mix(a, opacity * smoothstep(-capHalfPixel, capHalfPixel, distanceToRim), blend);
    fragColor = vec4(light * a, a);
}
