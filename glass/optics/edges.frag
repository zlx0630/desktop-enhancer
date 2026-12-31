// 沿窗口外侧的留白绘制。上沿沿用窗口底色，托盘连接处取两端底色，底部仅使用应用图标的代表色。
uniform sampler2D rim;
uniform vec4 box;
uniform vec4 top;
uniform vec4 nearPage;
uniform vec4 farPage;
uniform float white;
uniform float turn;
// 跨屏过门光缝：x=0 常规轮廓；±1 左右竖边，±2 上下横边；y=强度。
uniform vec4 portal;
in vec2 pixel;
out vec4 fragColor;

// 用与窗口等宽的局部坐标，让两页按层次左右内收，窄屏也保留可见页边。
vec4 sheet(vec4 paper, float inset, float start, float end) {
    float spread = (inset + 0.024 * (1.0 - paper.w)) * box.z;
    float radius = min(7.0, 2.0 * (end - start));
    float x = min(pixel.x, box.z - pixel.x) - spread;
    float y = end - pixel.y;
    float edge = length(max(vec2(radius - x, radius - y), vec2(0.0))) - radius;
    float alpha = (1.0 - smoothstep(-0.55, 0.55, edge)) * paper.w;
    return vec4(paper.rgb * white * alpha, alpha);
}

void main() {
    if (portal.x != 0.0) {
        if (abs(portal.x) >= 2.5) {
            // 最大化窗口外留白内的柔和投影：仅在窗口外侧衰减，两端平滑收口。
            float dist;
            float taper;
            if (portal.x < -2.5) {
                dist = max(0.0, box.z - pixel.x);
                taper = smoothstep(0.0, 14.0, pixel.y) * smoothstep(0.0, 14.0, box.w - pixel.y);
            } else if (portal.x < 3.5) {
                dist = max(0.0, pixel.x);
                taper = smoothstep(0.0, 14.0, pixel.y) * smoothstep(0.0, 14.0, box.w - pixel.y);
            } else {
                dist = max(0.0, pixel.y);
                taper = smoothstep(0.0, 18.0, pixel.x) * smoothstep(0.0, 18.0, box.z - pixel.x);
            }
            float alpha = clamp(exp(-dist * 0.56) * portal.y * taper, 0.0, 1.0);
            fragColor = vec4(0.0, 0.0, 0.0, alpha);
            return;
        }
        bool verticalSeam = abs(portal.x) < 1.5;
        float dist = verticalSeam
            ? (portal.x > 0.0 ? (box.z - pixel.x) : pixel.x)
            : (portal.x > 0.0 ? (box.w - pixel.y) : pixel.y);
        float along = verticalSeam ? (pixel.y / max(1.0, box.w)) : (pixel.x / max(1.0, box.z));
        float span = pow(max(0.0, 1.0 - pow(2.0 * along - 1.0, 2.0)), 1.45);
        float core = exp(-max(0.0, dist) * 0.58);
        float glow = exp(-max(0.0, dist) * 0.13);
        float alpha = clamp((glow * 0.56 + core * 0.92) * portal.y * span, 0.0, 1.0);
        vec3 col = mix(nearPage.rgb, vec3(1.0), clamp(core * 0.78, 0.0, 1.0)) * white;
        fragColor = vec4(col * alpha, alpha);
        return;
    }
    if (top.z > 0.0) {
        // 两侧用水平切线接回原窗口上沿。按曲线斜率自适应抗锯齿宽度，消除 1× 屏斜坡阶梯感。
        float ramp = min(0.49 * box.z, 3.3 * box.w);
        float rise = smoothstep(0.0, ramp, min(pixel.x, box.z - pixel.x));
        float signedY = pixel.y - box.w * (1.0 - rise);
        float aa = max(fwidth(signedY), 1.0);
        float alpha = smoothstep(-0.55 * aa, 0.55 * aa, signedY);
        vec3 tone = texture(rim, vec2((pixel.x + box.x - top.x) * top.z, 0.5)).rgb;
        fragColor = vec4(tone * alpha, alpha);
    } else if (top.z < 0.0) {
        // 连接处自然收腰，两端取各自的实际玻璃颜色，在同一输出色域内平滑过渡。
        float edge = min(pixel.x, box.z - pixel.x);
        float inset = min(0.29 * box.z, 1.5 * box.w);
        float y = 2.0 * pixel.y / box.w - 1.0;
        float dist = length(vec2(edge / inset, y)) - 1.0;
        float aa = max(fwidth(dist), 0.001);
        float alpha = top.y * smoothstep(-0.5 * aa, 0.5 * aa, dist);
        float u = clamp(pixel.x * -top.z, top.w, top.x - top.w);
        vec3 bar = texture(rim, vec2(u + top.x, 0.5)).rgb;
        vec3 popup = texture(rim, vec2(u, 0.5)).rgb;
        vec3 tone = mix(bar, popup, smoothstep(-1.0, 1.0, y));
        fragColor = vec4(tone * alpha, alpha);
    } else {
        // 远页比近页短，在同一条底边内先画远页，再合成近页。
        float end = box.w - 1.0;
        float split = floor(end * 0.6 + 0.5);
        // 同一应用的两页也能区分，换窗时仅让页边内收几像素。
        float shift = min(8.0 / box.z, 0.005) * turn;
        vec4 back = sheet(farPage, 0.080 + 0.6 * shift, split, end);
        back.rgb *= 0.84;
        vec4 front = sheet(nearPage, 0.034 + shift, 0.0, split);
        fragColor = front + back * (1.0 - front.a);
    }
}
