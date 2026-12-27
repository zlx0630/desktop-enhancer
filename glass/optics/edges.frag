// 沿窗口外侧的留白绘制。顶边只取上沿底色，底部仅使用应用图标的代表色。
uniform sampler2D rim;
uniform vec4 box;
uniform vec4 top;
uniform vec4 nearPage;
uniform vec4 farPage;
uniform float white;
uniform float turn;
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
    if (top.z > 0.0) {
        // 1. 两侧用水平切线接回原窗口上沿。窄带的采样中心始终落在这一扇窗口内。
        float ramp = min(0.49 * box.z, 3.3 * box.w);
        float rise = smoothstep(0.0, ramp, min(pixel.x, box.z - pixel.x));
        float alpha = smoothstep(-0.45, 0.55, pixel.y - box.w * (1.0 - rise));
        vec3 tone = texture(rim, vec2((pixel.x + box.x - top.x) * top.z, 0.5)).rgb;
        fragColor = vec4(tone * alpha, alpha);
    } else {
        // 2. 远页比近页短，在同一条底边内先画远页，再合成近页。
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
