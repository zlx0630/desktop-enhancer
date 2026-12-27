// 玻璃窗口的独立前景，KWin 负责颜色空间和整体透明度。
#include "colormanagement.glsl"
#include "saturation.glsl"

in vec2 texcoord0;
out vec4 fragColor;
uniform sampler2D sampler;
uniform sampler2D backdrop;
uniform vec4 modulation;
uniform vec4 windowBox;
uniform vec4 preview;
uniform vec4 selection;
uniform vec4 icons;
// 面板按输出发布的应用图标矩形，左右端点和上下端点均为玻璃局部坐标。
uniform vec4 trayIcons[32];
uniform int trayCount;
// 与面板圆角遮罩同序，弹窗和输入法的分段数为零。
uniform vec4 sections[24];
uniform int sectionCount;
uniform vec2 extent;
uniform vec2 sampleScale;
uniform float inputBase;
// 将弹窗自身的半透明底色换算到合成目标所用的参考白。
uniform float referenceWhite;
// 按当前合成目标参考白换算的局部亮度分界值，与下方采样颜色的平方同量纲。
uniform float lumaThreshold;
uniform bool launcher;
uniform bool solidSelections;
uniform vec3 accent;

/**
 * 识别流光选中条的底色和左侧标记，两者与白字混合后仍保留相近的通道差比例。
 * @param color 候选窗内的预乘颜色
 * @return 符合主题高亮特征时返回 true，灰白色笔画本身不代表选中
 */
bool candidateHighlight(vec3 color) {
    float green = color.g - color.r;
    return green > 0.002 && abs(color.b - color.r - green * 0.746) < 0.011 + 0.025 * green;
}

// Fcitx 已将高亮图片和白字合成一层。用预乘通道差分离底色，保留抗锯齿和左侧标记。
vec4 candidateSelection(vec4 ink, float green) {
    // 1. highlight.png 的底色为 (15,150,118,104)，左侧标记为 (49,216,171,249)。
    float stripe = smoothstep(0.43, 0.60, green);
    float mask = green / mix(135.0 / 255.0, 167.0 / 255.0, stripe);
    float letters = clamp(ink.r - mask * mix(15.0, 49.0, stripe) / 255.0, 0.0, 1.0);
    // 2. 取色器已按候选白字限制底色亮度，直接复用选中色，仅提亮左侧标记。
    vec3 mark = mix(accent, vec3(1.0), 0.22);
    // 3. 只在字形与底色交叠的像素内提高笔画覆盖率，保持字心、圆角和字形边界原样。
    float fill = min(1.0 - letters, mask * mix(255.0 / 104.0, 1.0, stripe));
    float weight = 0.52 * letters * fill;
    vec3 color = mix(accent, mark, stripe) * (fill - weight) + vec3(letters + weight);
    return vec4(color, fill + letters);
}

/**
 * 将 Qt 原生浅字的横向 RGB 或 BGR 边缘还原为单通道覆盖率。
 * @param ink 与玻璃底层合成后的窗口像素
 * @return 中心采样的笔画和相应透明度，原生灰度、图标与不确定的像素保持原样
 */
vec4 qtSubpixelInk(vec4 ink) {
    // 1. 普通预乘图标的任一通道都不会超过透明度。Qt 的字形透明度取三通道均值，单通道可以超出。
    float high = max(ink.r, max(ink.g, ink.b));
    float low = min(ink.r, min(ink.g, ink.b));
    const float tolerance = 1.5 / 255.0;
    if (high - low <= tolerance || ink.a >= 1.0) return ink;
    float mean = dot(ink.rgb, vec3(1.0 / 3.0));
    // 白字覆盖率变化时，剩余透明度与剩余灰度的比例不变。等通道像素已在上方返回。
    float slope = (1.0 - ink.a) / (1.0 - mean);
    // 2. 启动台背景由 DashboardGlass 的 #91 和 Plasma 的 0.737 叠加。整屏文字可直接核对底色，无需额外采样。
    const float shade = (145.0 / 255.0) * 0.737;
    bool onShade = launcher && abs(ink.a - mix(shade, 1.0, mean)) <= tolerance;
    if (!onShade && high <= ink.a + tolerance) {
        // 3. 搜索框、顶栏弧面等还有一层底色。检查同一行相邻像素的透明度比例，跳过平涂色块。
        if (slope < 0.30 || slope > 1.05 || ink.a >= 0.97 || high - low < 0.075 * high) return ink;
        vec4 left = textureOffset(sampler, texcoord0, ivec2(-1, 0));
        vec4 right = textureOffset(sampler, texcoord0, ivec2(1, 0));
        vec4 other = abs(left.a - ink.a) > abs(right.a - ink.a) ? left : right;
        // 普通弹窗要求相邻笔画也有子像素特征。深色蒙层会遮盖该特征，改为排除整片同色的图标和阴影。
        if (slope < 0.45) {
            vec2 tint = vec2(left.r - left.b, right.r - right.b);
            vec2 fringe = (ink.r - ink.b) * (1.0 - vec2(left.a, right.a)) - tint * (1.0 - ink.a);
            if (all(lessThan(abs(fringe), vec2(2.0 * tolerance)))) return ink;
        } else if (sectionCount == 0) {
            vec3 excess = max(left.rgb - left.a, right.rgb - right.a);
            if (all(lessThanEqual(excess, vec3(tolerance)))) return ink;
        }
        float adjacent = dot(other.rgb, vec3(1.0 / 3.0));
        float residual = (1.0 - other.a) * (1.0 - mean) - (1.0 - ink.a) * (1.0 - adjacent);
        if (abs(other.a - ink.a) < 0.03 || abs(residual) > 2.0 * tolerance) return ink;
    }
    // 4. 两种子像素顺序的中心都是绿色。同步还原透明度，避免窄笔画出现双边或变粗。
    return vec4(ink.ggg, clamp(ink.a + (ink.g - mean) * slope, ink.g, 1.0));
}

/**
 * Cairo 按中心通道合成字形透明度。只修正与当前行底色及候选字透明度一致的边缘。
 * @param ink 流光候选窗原始像素
 * @param margin 当前行序号左侧的底色
 * @param selected 当前行是否有流光高亮
 * @return 还原后的预乘颜色，保留原来的选中标记与灰度笔画
 */
vec4 candidateSubpixelInk(vec4 ink, vec4 margin, bool selected) {
    // 1. 用同一行的底色还原白字覆盖率，防止把选中条自身的颜色也去掉。
    if (selected && margin.g < 1.0) {
        float stroke = clamp((ink.g - margin.g) / (1.0 - margin.g), 0.0, 1.0);
        vec4 predicted = mix(margin, vec4(1.0), stroke);
        const float tolerance = 2.0 / 255.0;
        if (abs(ink.a - predicted.a) <= tolerance && any(greaterThan(abs(ink.rb - predicted.rb), vec2(tolerance))))
            return predicted;
    }
    // 2. 普通候选字和序号用不同的浅灰，给字色差异留出透明度容差。
    if (!selected && max(margin.r, max(margin.g, margin.b)) < 0.01 &&
        abs(ink.a - mix(margin.a, 1.0, ink.g)) <= 0.035) return vec4(ink.ggg, ink.a);
    return ink;
}

/**
 * 为流光竖排候选的序号和正文取同一个背景色，避免明暗交界穿过笔画。
 * @param y 相对模糊区域顶部的逻辑纵坐标
 * @return 行中心文字区的背景色，仍在本次输出的参考白空间内
 */
vec3 candidateBackdrop(float y) {
    // 1. 内容边距 21 减去阴影 16，上下各留 5。12 磅鸿蒙黑体加行距约 31，按实际高度均分以消除取整误差。
    float height = max(1.0, extent.y - 10.0);
    float rows = max(1.0, floor(height / 31.0 + 0.5));
    float pitch = height / rows;
    float row = clamp(floor((y - 5.0) / pitch), 0.0, rows - 1.0);
    float center = 5.0 + (row + 0.5) * pitch;
    // 2. 从序号到候选文字取三点，避开右侧翻页键和长行末尾的空白。
    float left = min(23.0, extent.x * 0.5);
    float right = clamp(extent.x - 50.0, left, 114.0);
    vec2 uv = vec2(0.5 * (left + right) * sampleScale.x, 1.0 - center * sampleScale.y);
    vec2 delta = vec2(0.5 * (right - left) * sampleScale.x, 0.0);
    return 0.25 * (textureLod(backdrop, uv - delta, 0.0).rgb + 2.0 * textureLod(backdrop, uv, 0.0).rgb
                   + textureLod(backdrop, uv + delta, 0.0).rgb);
}

vec4 adapt(vec4 ink, vec2 pixel) {
    // 1. 只处理玻璃内部的字形和单色符号，窗口缩略图保持原始画面。
    // 普通字形最淡的边缘也要同步换色。候选窗单独沿用主题的透明度阈值。
    float alphaCutoff = inputBase > 0.0 ? 0.075 : 0.0;
    if (ink.a <= alphaCutoff || any(lessThan(pixel, vec2(0.0))) || any(greaterThanEqual(pixel, extent))) return ink;
    if ((pixel.x >= icons.x && pixel.x < icons.y) || (pixel.x >= icons.z && pixel.x < icons.w)) return ink;
    for (int i = 0; i < trayCount; ++i) {
        vec4 box = trayIcons[i];
        if (all(greaterThanEqual(pixel, box.xy)) && all(lessThan(pixel, box.zw))) return ink;
    }
    if (all(greaterThanEqual(pixel, preview.xy)) && all(lessThan(pixel, preview.xy + preview.zw))) return ink;
    if (all(greaterThanEqual(pixel, selection.xy)) && all(lessThan(pixel, selection.xy + selection.zw))) return ink;

    // 仅识别流光主题的两种高亮，缺少壁纸主色时沿用主题。普通候选字与翻页按钮不参与染色。
    vec2 uv = pixel * sampleScale;
    uv.y = 1.0 - uv.y;
    bool themed = any(greaterThan(accent, vec3(0.0)));
    // 流光主题右下角的两个翻页按钮各宽 22 像素，连同内边距保留原有的图标明暗处理。
    bool candidateText = inputBase > 0.0 && (pixel.x < extent.x - 50.0 || pixel.y < extent.y - 32.0);
    // 2. 在字色判断前还原子像素边缘。启动台不透明的应用图标和候选窗翻页按钮沿用原路径。
    if (inputBase == 0.0) {
        if (launcher && ink.a >= 0.97) return ink;
        ink = qtSubpixelInk(ink);
    } else {
        bool edge = pixel.x >= 16.0 && abs(ink.r - ink.g) + abs(ink.g - ink.b) > 1.5 / 255.0;
        bool selected = false;
        // 候选字会盖住选中底色。边缘修正和不透明笔画共用本行的左侧留白，只采样一次。
        if (candidateText && (edge || (themed && ink.a >= 0.99))) {
            float marginX = (16.0 - windowBox.x) / windowBox.z;
            vec4 margin = textureLod(sampler, vec2(marginX, texcoord0.y), 0.0);
            selected = candidateHighlight(margin.rgb);
            if (edge) ink = candidateSubpixelInk(ink, margin, selected);
        }
        if (themed && candidateHighlight(ink.rgb)) return candidateSelection(ink, ink.g - ink.r);
        if (themed && selected && ink.a >= 0.99) return ink;
    }

    // 3. 候选窗离开特效时自带黑色安全底。预乘颜色不变，仅抵消底图贡献的透明度。
    float peak = max(ink.r, max(ink.g, ink.b));
    // 启动器原生蒙层同样保留为失效回退，接管后保留少许遮光区分各组。
    float base = launcher ? 0.38 : inputBase;
    if (base > 0.0) {
        ink.a = max(peak, (ink.a - base) / (1.0 - base));
        if (ink.a <= alphaCutoff) return ink;
    }
    float floorValue = min(ink.r, min(ink.g, ink.b));
    float chroma = (peak - floorValue) / ink.a;
    // 抗锯齿边缘已按覆盖率预乘。按还原后的亮度识别浅色笔画，避免把字形边缘再次削薄。
    float coverage = candidateText ? smoothstep(0.0, 0.04, floorValue) : smoothstep(0.18, 0.48, floorValue);
    if (inputBase == 0.0) coverage = max(coverage, smoothstep(0.81, 0.94, floorValue / ink.a));
    coverage *= 1.0 - smoothstep(0.23, 0.46, chroma);
    if (coverage <= 0.0) return ink;

    // 4. 托盘高亮和文字已合在同一层。取笔画四周的最低覆盖率，区分透明留白、半透明底色和实色选中块。
    vec3 under = vec3(0.0);
    if (candidateText) under = candidateBackdrop(pixel.y);
    else if (sectionCount == 0) under = texture(backdrop, uv).rgb;
    // 同一段文字按整段的背景选色，避免一个字跨过亮度分界时被切成黑白两半。
    for (int i = 0; i < sectionCount; ++i) {
        vec4 section = sections[i];
        if (pixel.x >= section.x) continue;
        vec2 start = vec2(section.y * sampleScale.x, 1.0 - section.w * sampleScale.y);
        float span = (section.z - section.y) * sampleScale.x;
        for (int j = 0; j < 5; ++j) {
            under += textureLod(backdrop, start + vec2((float(j) + 0.5) * span / 5.0, 0.0), 0.0).rgb;
        }
        under *= 0.2;
        break;
    }
    // 玻璃上的深字采用炭灰，保留候选窗已经校准的深色。
    vec3 darkText = inputBase > 0.0 ? vec3(0.048, 0.054, 0.067) : vec3(0.094, 0.106, 0.133);
    vec3 dark = darkText * ink.a + 0.36 * (ink.rgb - floorValue);
    float stroke = ink.a;
    if (solidSelections) {
        vec4 tl = textureOffset(sampler, texcoord0, ivec2(-5, -6));
        vec4 tr = textureOffset(sampler, texcoord0, ivec2(5, -6));
        vec4 bl = textureOffset(sampler, texcoord0, ivec2(-5, 6));
        vec4 br = textureOffset(sampler, texcoord0, ivec2(5, 6));
        // “年”的两横也可能相隔 6 像素，“日”的拐角会同时覆盖横纵邻居。高亮底色还需填满同侧的方角。
        if (ink.a < 0.995 && (ink == tl || ink == tr || ink == bl || ink == br)) {
            bool topMatch = ink == tl || ink == tr;
            bool leftMatch = topMatch ? ink == tl : ink == bl;
            vec2 d = vec2(leftMatch ? -2.0 : 2.0, topMatch ? -2.0 : 2.0) / vec2(textureSize(sampler, 0));
            if (ink == textureLod(sampler, texcoord0 + d, 0.0)
                && ink == textureLod(sampler, texcoord0 + vec2(d.x, 0.0), 0.0)
                && ink == textureLod(sampler, texcoord0 + vec2(0.0, d.y), 0.0)) return ink;
        }
        vec4 top = min(tl, tr);
        vec4 bottom = min(bl, br);
        vec4 corners = min(top, bottom);
        if (corners.a >= 0.075) {
            // 密集的笔画可能同时盖住四角。再用同一行两侧的留白确认，避免把字形边缘当成高亮。
            vec4 sides = min(textureOffset(sampler, texcoord0, ivec2(-8, 0)),
                             textureOffset(sampler, texcoord0, ivec2(7, 0)));
            vec4 tint = min(corners, sides);
            // 比较上、下、左右三组中最低的两个不透明度，允许一个 8 位色阶的量化误差。
            float second = min(max(top.a, bottom.a), max(corners.a, sides.a));
            if (corners.a >= 0.995 && ink.a >= 0.995) {
                if (min(corners.r, min(corners.g, corners.b)) < 0.65 || sides.a >= 0.995) return ink;
            } else if (tint.a >= 0.075 && tint.a < 0.995 && second - tint.a < 1.5 / 255.0) {
                // 至少两处留白的不透明度一致才合入高亮。底色已经预乘，反色只替换上面的笔画。
                if (ink.a <= tint.a) return ink;
                under = under * (1.0 - tint.a) + referenceWhite * tint.rgb;
                stroke = (ink.a - tint.a) / (1.0 - tint.a);
                dark = mix(tint.rgb, darkText, stroke);
            }
        }
    }

    // 5. 在当前输出的亮度范围内判断局部明暗，保留启动器图标及其抗锯齿边缘。
    float luma = dot(under * under, vec3(0.2126, 0.7152, 0.0722));
    if (luma > lumaThreshold) {
        if (launcher && (textureOffset(sampler, texcoord0, ivec2(1, 0)).a >= 0.97 ||
                         textureOffset(sampler, texcoord0, ivec2(-1, 0)).a >= 0.97 ||
                         textureOffset(sampler, texcoord0, ivec2(0, 1)).a >= 0.97 ||
                         textureOffset(sampler, texcoord0, ivec2(0, -1)).a >= 0.97)) return ink;
        // 只给中性深字加实抗锯齿边缘。按笔画覆盖率混合预乘颜色和透明度，不向周围像素扩散。
        float weight = 0.38 * stroke * (1.0 - smoothstep(0.04, 0.14, chroma));
        vec4 target = mix(vec4(dark, ink.a), vec4(darkText, 1.0), weight);
        ink = mix(ink, target, coverage);
    }
    return ink;
}

void main() {
    vec2 pixel = windowBox.xy + vec2(texcoord0.x, 1.0 - texcoord0.y) * windowBox.zw;
    vec4 ink = adapt(texture(sampler, texcoord0), pixel);
    vec4 color = sourceEncodingToNitsInDestinationColorspace(ink);
    fragColor = nitsToDestinationEncoding(adjustSaturation(color) * modulation);
}
