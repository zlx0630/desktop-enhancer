// 中心和弧边只读系统模糊后的同一张底图。valid 使用逻辑像素，ambient 使用纹理像素。
uniform sampler2D backdrop;
uniform vec2 texel;
uniform vec4 valid;
uniform vec4 ambient;
uniform vec4 box;
uniform float refractionWidth;
uniform float cornerRadius;
// 输入状态印章的右上圆角。普通玻璃为零，只需要叠加边缘折射。
uniform float sealRadius;
uniform float opacity;
in vec2 pixel;
out vec4 fragColor;

void main() {
    // 1. 圆角的有符号距离决定弧面方向和厚度，胶囊间隙完全透出原画。
    vec2 halfBox = box.zw * 0.5;
    vec2 p = pixel - box.xy - halfBox;
    float radius = min(min(halfBox.x, halfBox.y), cornerRadius);
    if (sealRadius > 0.0 && p.x > 0.0 && p.y < 0.0) radius = sealRadius;
    vec2 q = abs(p) - halfBox + radius;
    vec2 corner = max(q, 0.0);
    float arc = length(corner);
    float distanceToRim = radius - arc - min(max(q.x, q.y), 0.0);
    if (distanceToRim <= 0.0) discard;

    // 2. smoothstep 最大斜率为 1.5，位移取带宽的 40%，采样深度始终递增，避免边缘翻折。
    float band = min(radius, refractionWidth);
    float edge = band > 0.0 ? 1.0 - smoothstep(0.0, band, distanceToRim) : 0.0;
    if (edge <= 0.0 && sealRadius <= 0.0) discard;
    vec2 normal = sign(p) * corner / max(arc, 0.001);
    vec2 source = pixel - normal * (0.4 * band * edge);
    // 状态框比原生单行遮罩略高，上下只取遮罩内的模糊色。
    if (sealRadius > 0.0) source = clamp(source, vec2(4.0), box.zw - 4.0);

    // 3. 在玻璃分段和本次重绘范围内各留半个纹素，防止线性过滤带入相邻间隙的颜色。
    vec2 lo = max(box.xy, valid.xy);
    vec2 hi = min(box.xy + box.zw, valid.xy + valid.zw);
    vec2 inset = 0.5 * min(hi - lo, valid.zw / ambient.zw);
    vec2 unit = (clamp(source, lo + inset, hi - inset) - valid.xy) / valid.zw;
    vec2 uv = (ambient.xy + unit * ambient.zw) * texel;
    vec3 light = texture(backdrop, vec2(uv.x, 1.0 - uv.y)).rgb;

    // 4. 只叠加折射后的背景原色，避免在均匀暗底上画出固定的左上亮边。
    float a = (sealRadius > 0.0 ? 1.0 : 0.62 * edge) * opacity * smoothstep(0.0, 1.15, distanceToRim);
    fragColor = vec4(light * a, a);
}
