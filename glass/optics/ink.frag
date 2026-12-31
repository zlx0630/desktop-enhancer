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
// 宿主可见文本的左、上、右、下边界，按上沿排序，与 GlassText::maxAreas 一致。
uniform vec4 labels[160];
uniform int labelCount;
// 单个标签的最大逻辑高度，用于跳过完整位于当前像素上方的行。
uniform float maxLabelHeight;
uniform vec2 extent;
uniform vec2 sampleScale;
uniform float inputBase;
// 将弹窗自身的半透明底色换算到合成目标所用的参考白。
uniform float referenceWhite;
// 按当前合成目标参考白换算的局部亮度分界值，与下方采样颜色的平方同量纲。
uniform float lumaThreshold;
uniform bool launcher;
uniform bool plasmaTooltip;
uniform bool solidSelections;
uniform float panelFocus;
uniform vec3 accent;
// (earGrow, twitchL, twitchR, earGlow)
uniform vec4 imeEars;
// (streakProg, blinkScale, beadSquash, miniLife)
uniform vec4 imeFx;
// (beadY, beadVel)；beadY<=0 时回退到行中心静态位置。
uniform vec2 imeBead;

/**
 * 识别流光选中条的底色和左侧标记，两者与白字混合后仍保留相近的通道差比例。
 * @param color 候选窗内的预乘颜色
 * @return 符合主题高亮特征时返回 true，灰白色笔画本身不代表选中
 */
bool candidateHighlight(vec3 color) {
    float green = color.g - color.r;
    return green > 0.002 && abs(color.b - color.r - green * 0.746) < 0.011 + 0.025 * green;
}

/**
 * 从 Fcitx 合成的选中条中分离原有白字，只给左侧标记加光。
 * @param ink 选中条的预乘颜色
 * @param light 标记向白色混合的比例
 * @return 保留原有字形和抗锯齿的选中条颜色
 */
vec4 candidateSelection(vec4 ink, float light) {
    // 1. highlight.png 的底色为 (15,150,118,104)，左侧标记为 (49,216,171,249)。
    float green = ink.g - ink.r;
    float stripe = smoothstep(0.43, 0.60, green);
    float mask = green / mix(135.0 / 255.0, 167.0 / 255.0, stripe);
    float letters = clamp(ink.r - mask * mix(15.0, 49.0, stripe) / 255.0, 0.0, 1.0);
    // 2. 取色器已按候选白字限制底色亮度，直接复用选中色，仅提亮左侧标记。
    vec3 mark = mix(accent, vec3(1.0), light);
    // 3. 只在字形与底色交叠的像素内提高笔画覆盖率，保持字心、圆角和字形边界原样。
    // stripe 区域原始 alpha 为 249/255，按实际不透明度归一化，以便 light=0 时彻底抹平旧竖条。
    float fill = min(1.0 - letters, mask * mix(255.0 / 104.0, 255.0 / 249.0, stripe));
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
        // 普通弹窗和顶栏都要先排除与周围底色比例一致的灰度抗锯齿边缘，避免抹掉彩色半透明底色。
        vec2 tint = vec2(left.r - left.b, right.r - right.b);
        vec2 fringe = (ink.r - ink.b) * (1.0 - vec2(left.a, right.a)) - tint * (1.0 - ink.a);
        if (all(lessThan(abs(fringe), vec2(2.0 * tolerance)))) return ink;
        if (slope >= 0.45 && sectionCount == 0) {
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
 * 让流光竖排的短线和文字采样共用同一条行中线。
 * @param y 相对模糊区域顶部的逻辑纵坐标
 * @return 对应候选行的中心纵坐标，单位为逻辑像素
 */
float candidateCenter(float y) {
    // 内容边距 21 减去阴影 16，上下各留 5。12 磅鸿蒙黑体加行距约 31，按实际高度均分以消除取整误差。
    float height = max(1.0, extent.y - 10.0);
    float rows = max(1.0, floor(height / 31.0 + 0.5));
    float pitch = height / rows;
    float row = clamp(floor((y - 5.0) / pitch), 0.0, rows - 1.0);
    return 5.0 + (row + 0.5) * pitch;
}

/**
 * 绘制 7px 嘿咻滚珠与快打迷你分身，支持横向打字压扁与纵向切行拉伸。
 */
vec4 drawBead(vec4 outCol, vec2 pixel, float cy, float squash, float vel, float miniLife) {
    float cx = 12.5;
    if (miniLife > 0.01) {
        float arc = sin(3.14159265 * miniLife);
        float miniR = 1.85 * clamp(arc * 1.15, 0.0, 1.15);
        vec2 miniC = vec2(cx - 2.8 - 1.6 * arc, cy - 6.2 * arc);
        float dm = length(pixel - miniC);
        float rimA = (1.0 - smoothstep(miniR - 0.35, miniR + 0.85, dm)) * clamp(arc * 1.4, 0.0, 1.0);
        float coreA = (1.0 - smoothstep(miniR - 0.45, miniR + 0.35, dm)) * clamp(arc * 1.4, 0.0, 1.0);
        vec4 rimSrc = vec4(vec3(0.95) * rimA, rimA);
        vec4 coreSrc = vec4(vec3(0.047, 0.055, 0.055) * coreA, coreA);
        outCol = rimSrc + outCol * (1.0 - rimSrc.a);
        outCol = coreSrc + outCol * (1.0 - coreSrc.a);
    }

    float sx = clamp((1.0 + squash * 0.14) / (1.0 + abs(vel) * 0.65), 0.64, 1.32);
    float sy = clamp(1.0 / sx, 0.76, 1.62);
    vec2 q = (pixel - vec2(cx, cy)) / vec2(sx, sy);
    float d = length(q);
    float rCore = 3.25;
    float haloA = (1.0 - smoothstep(rCore + 0.6, rCore + 2.6, d)) * 0.36;
    vec3 glowCol = mix(accent, vec3(1.0), 0.35);
    vec4 haloSrc = vec4(glowCol * haloA, haloA);
    outCol = haloSrc + outCol * (1.0 - haloSrc.a);

    float rimA = 1.0 - smoothstep(rCore + 0.65, rCore + 1.45, d);
    vec4 rimSrc = vec4(vec3(0.96) * rimA, rimA);
    outCol = rimSrc + outCol * (1.0 - rimSrc.a);

    float coreA = 1.0 - smoothstep(rCore - 0.45, rCore + 0.35, d);
    vec4 coreSrc = vec4(vec3(0.047, 0.055, 0.055) * coreA, coreA);
    outCol = coreSrc + outCol * (1.0 - coreSrc.a);

    float glintA = (1.0 - smoothstep(0.25, 0.85, length(pixel - vec2(cx - 1.0 * sx, cy - 1.0 * sy)))) * 0.72 * coreA;
    vec4 glintSrc = vec4(vec3(glintA), glintA);
    outCol = glintSrc + outCol * (1.0 - glintSrc.a);
    return outCol;
}

/**
 * 在选中行左侧绘制嘿咻滚珠与快打迷你分身，用平直高亮条替代旧绿色竖线。
 * @param ink 当前选中条的原始像素
 * @param pixel 相对候选窗玻璃左上角的逻辑坐标
 * @return 带嘿咻滚珠的选中条颜色，不侵占 x>=20 的候选序号区域
 */
vec4 drawCandidateMark(vec4 ink, vec2 pixel) {
    // 1. 抹平 highlight.png 内烘焙的旧竖条，保留均匀壁纸色选中底块。
    vec4 resting = candidateSelection(ink, 0.0);
    // 2. 宿主提供行位置时，滚珠改在 overlayCandidateFx 中跨行滑动绘制。
    if (imeBead.x > 0.0) return resting;
    float cy = candidateCenter(pixel.y);
    if (pixel.x < 4.5 || pixel.x > 19.5 || abs(pixel.y - cy) > 14.0) return resting;
    return drawBead(resting, pixel, cy, imeFx.z, 0.0, imeFx.w);
}

/**
 * 为流光竖排候选的序号和正文取同一个背景色，避免明暗交界穿过笔画。
 * @param y 相对模糊区域顶部的逻辑纵坐标
 * @return 行中心文字区的背景色，仍在本次输出的参考白空间内
 */
vec3 candidateBackdrop(float y) {
    // 1. 仅在行中线判断明暗。
    float center = candidateCenter(y);
    // 2. 从序号到候选文字取三点，避开右侧翻页键和长行末尾的空白。
    float left = min(23.0, extent.x * 0.5);
    float right = clamp(extent.x - 50.0, left, 114.0);
    vec2 uv = vec2(0.5 * (left + right) * sampleScale.x, 1.0 - center * sampleScale.y);
    vec2 delta = vec2(0.5 * (right - left) * sampleScale.x, 0.0);
    return 0.25 * (textureLod(backdrop, uv - delta, 0.0).rgb + 2.0 * textureLod(backdrop, uv, 0.0).rgb
                   + textureLod(backdrop, uv + delta, 0.0).rgb);
}

/**
 * 同一标题、日期或列表项共用中线三处底色。只对文字像素查找，图标沿用原有保护区。
 * @param pixel 未缩放的玻璃局部坐标
 * @return 命中的文字框，未命中时返回空矩形
 */
vec4 textArea(vec2 pixel) {
    // 启动台可能同时有上百个标签，按上沿二分定位到首个可能相交的标签。
    int start = 0;
    int end = labelCount;
    while (start < end) {
        int mid = (start + end) / 2;
        if (labels[mid].y + maxLabelHeight <= pixel.y) start = mid + 1;
        else end = mid;
    }
    for (int i = start; i < labelCount; ++i) {
        vec4 box = labels[i];
        if (box.y > pixel.y) break;
        if (pixel.y < box.w && pixel.x >= box.x && pixel.x < box.z) return box;
    }
    return vec4(0.0);
}

/**
 * 还原标签下方的半透明高亮，整段使用同一个底色和判断结果。
 * @param box 文字框，已包含抗锯齿余量
 * @return 标签两侧中段的预乘底色，避开相邻行和圆角边界
 */
vec4 labelTint(vec4 box) {
    vec4 bounds = (box - windowBox.xyxy) / windowBox.zwzw;
    bounds.yw = 1.0 - bounds.yw;
    bounds.yw = mix(bounds.yw, bounds.wy, 0.36);
    vec4 left = min(textureLod(sampler, bounds.xy, 0.0), textureLod(sampler, bounds.xw, 0.0));
    vec4 right = min(textureLod(sampler, bounds.zy, 0.0), textureLod(sampler, bounds.zw, 0.0));
    return min(left, right);
}

/**
 * 从顶栏同一高度的留白还原原始笔画。弧面纵向渐变会使最淡的白色字边和底色混在一起。
 * @param pixel 玻璃局部坐标
 * @param ink 弧面与前景叠加后的预乘颜色
 * @return 匹配浅字时返回背景预乘颜色和笔画覆盖率，负覆盖率表示沿用一般图标规则
 */
vec4 panelStroke(vec2 pixel, vec4 ink) {
    // 1. 仅对有留白边距的宽胶囊（标题、时钟等）分离底色；圆形图标按钮（如启动器）直接走通用路径。
    //    上下圆角区按圆弧弦长动态内收取样点，避免取到圆角外透明区把胶囊上下沿误反色成深带。
    for (int i = 0; i < sectionCount; ++i) {
        vec4 section = sections[i];
        if (pixel.x >= section.x) continue;
        float halfH = max(1.0, extent.y * 0.5);
        float dy = clamp(abs(pixel.y - section.w), 0.0, halfH - 1.0);
        float capInset = halfH - sqrt(max(0.0, halfH * halfH - dy * dy));
        float inset = max(6.0, capInset + 3.0);
        if (section.z - section.y < max(extent.y + 16.0, 2.0 * inset + 4.0)) break;
        vec2 x = (section.yz + vec2(inset, -inset) - windowBox.x) / windowBox.z;
        vec4 left = textureLod(sampler, vec2(x.x, texcoord0.y), 0.0);
        vec4 right = textureLod(sampler, vec2(x.y, texcoord0.y), 0.0);
        vec4 base = left.a < right.a ? left : right;
        // 2. 只有能由同一层浅字解释的像素才分离。胶囊最外圈同色抗锯齿边缘直接保留原底色。
        if (base.a < 0.01 || base.a >= 0.96) break;
        if (ink.a < base.a) {
            if (length(ink.rgb * base.a - base.rgb * ink.a) <= 0.06 * base.a)
                return vec4(base.rgb, 0.0);
            break;
        }
        float stroke = (ink.a - base.a) / (1.0 - base.a);
        vec3 residual = ink.rgb - base.rgb * (1.0 - stroke);
        float tolerance = 2.0 / 255.0;
        if (all(lessThanEqual(abs(residual - stroke), vec3(tolerance + 0.085 * stroke))))
            return vec4(base.rgb, stroke);
        break;
    }
    return vec4(-1.0);
}

/**
 * 按背景彩度动态调整亮暗门槛：中性白/灰沿用原阈值，高饱和彩底（如亮蓝）保留清晰白字。
 */
bool isBrightBackdrop(vec3 color) {
    float bgMax = max(color.r, max(color.g, color.b));
    float bgMin = min(color.r, min(color.g, color.b));
    float bgChroma = clamp((bgMax - bgMin) / max(referenceWhite, 0.001), 0.0, 1.0);
    float luma = dot(color * color, vec3(0.2126, 0.7152, 0.0722));
    return luma > lumaThreshold + (0.14 * bgChroma) * referenceWhite * referenceWhite;
}

vec4 adapt(vec4 ink, vec2 pixel) {
    // 1. 只处理玻璃内部的字形和单色符号，窗口缩略图保持原始画面。
    // 普通字形最淡的边缘也要同步换色。候选窗单独沿用主题的透明度阈值。
    float alphaCutoff = inputBase > 0.0 ? 0.075 : 0.0;
    if (ink.a <= alphaCutoff || any(lessThan(pixel, vec2(0.0))) || any(greaterThanEqual(pixel, extent))) return ink;
    // Plasma 复用提示窗。普通提示保留主题字色，透明任务预览只调整标题和控件。
    vec4 label = vec4(0.0);
    if (plasmaTooltip) {
        float inset = min(6.0, extent.x * 0.25);
        float y = 1.0 - (extent.y * 0.5 - windowBox.y) / windowBox.w;
        vec2 x = (vec2(inset, extent.x - inset) - windowBox.x) / windowBox.z;
        float left = textureLod(sampler, vec2(x.x, y), 0.0).a;
        float right = textureLod(sampler, vec2(x.y, y), 0.0).a;
        if (min(left, right) >= 0.6) return ink;
        // 缩略图可能含有整片白色。只放行宿主确认的文字和图标，首帧布局未到时保留原图。
        label = textArea(pixel);
        if (label.z == 0.0) return ink;
    }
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
        if (launcher && ink.a >= 0.97) {
            label = textArea(pixel);
            if (label.z == 0.0) return ink;
        }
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
        if (themed && candidateHighlight(ink.rgb)) return drawCandidateMark(ink, pixel);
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
    // 先还原顶栏最细的一层字边，再判断是否跳过。透明度保持原值，避免重复混入弧面。
    vec4 panel = vec4(-1.0);
    if (sectionCount > 0 && ink.a < 1.0) panel = panelStroke(pixel, ink);
    if (panel.a == 0.0 || (panel.a < 0.0 && coverage <= 0.0)) return ink;

    // 4. 托盘高亮和文字已合在同一层。取笔画四周的最低覆盖率，区分透明留白、半透明底色和实色选中块。
    vec3 under = vec3(0.0);
    if (candidateText) under = candidateBackdrop(pixel.y);
    else if (sectionCount == 0) {
        if (label.z == 0.0) label = textArea(pixel);
        if (label.z > label.x) {
            vec2 center = (label.xy + label.zw) * 0.5 * sampleScale;
            center.y = 1.0 - center.y;
            float labelH = label.w - label.y;
            bool multiLine = labelH > 28.0;
            vec2 span = vec2((label.z - label.x) * sampleScale.x / 3.0, 0.0);
            vec3 uL = textureLod(backdrop, center - span, 0.0).rgb;
            vec3 uC = textureLod(backdrop, center, 0.0).rgb;
            vec3 uR = textureLod(backdrop, center + span, 0.0).rgb;
            bool bL = isBrightBackdrop(uL);
            bool bC = isBrightBackdrop(uC);
            bool bR = isBrightBackdrop(uR);
            bool horizSplit = (bL != bC) || (bC != bR);
            bool vertSplit = false;
            if (multiLine) {
                float dy = labelH * 0.28 * sampleScale.y;
                bool bT = isBrightBackdrop(textureLod(backdrop, center + vec2(0.0, dy), 0.0).rgb);
                bool bB = isBrightBackdrop(textureLod(backdrop, center - vec2(0.0, dy), 0.0).rgb);
                vertSplit = (bT != bB) || (bT != bC);
            }
            if (horizSplit || vertSplit) {
                // 单行固定取垂直中线，多行按行中心量化，避免单个字符被水平切成上下两半色。
                float localY = center.y;
                if (multiLine) {
                    float lines = max(2.0, floor(labelH / 18.0 + 0.5));
                    float lineH = labelH / lines;
                    float row = clamp(floor((pixel.y - label.y) / lineH), 0.0, lines - 1.0);
                    localY = 1.0 - (label.y + (row + 0.5) * lineH) * sampleScale.y;
                }
                if (horizSplit) {
                    // 标签横跨左右明暗交界时改按字符宽度局部取样，保留暗侧白字与亮侧深字。
                    float charSpan = min(6.0, (label.z - label.x) * 0.15) * sampleScale.x;
                    vec2 localUv = vec2(pixel.x * sampleScale.x, localY);
                    under = (textureLod(backdrop, localUv - vec2(charSpan, 0.0), 0.0).rgb
                           + 2.0 * textureLod(backdrop, localUv, 0.0).rgb
                           + textureLod(backdrop, localUv + vec2(charSpan, 0.0), 0.0).rgb) * 0.25;
                } else {
                    vec2 rowCenter = vec2(center.x, localY);
                    under = (textureLod(backdrop, rowCenter - span, 0.0).rgb
                           + textureLod(backdrop, rowCenter, 0.0).rgb
                           + textureLod(backdrop, rowCenter + span, 0.0).rgb) / 3.0;
                }
            } else {
                under = (uL + uC + uR) / 3.0;
            }
        } else {
            under = texture(backdrop, uv).rgb;
        }
    }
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
        // 含未读染色等有色底色的宽胶囊，按整段留白均色合并底色再判黑白字；跳过圆形图标按钮与中性白图标。
        if (section.z - section.y >= extent.y + 16.0) {
            float midY = 1.0 - (section.w - windowBox.y) / windowBox.w;
            vec2 sx = (section.yz + vec2(6.0, -6.0) - windowBox.x) / windowBox.z;
            vec4 left = textureLod(sampler, vec2(sx.x, midY), 0.0);
            vec4 right = textureLod(sampler, vec2(sx.y, midY), 0.0);
            vec4 secBase = left.a < right.a ? left : right;
            float secPeak = max(secBase.r, max(secBase.g, secBase.b));
            float secFloor = min(secBase.r, min(secBase.g, secBase.b));
            if (abs(left.a - right.a) < 0.08 && secBase.a >= 0.25 && secBase.a < 0.96
                && (secPeak - secFloor) > 0.04 * secBase.a)
                under = under * (1.0 - secBase.a) + referenceWhite * secBase.rgb;
        }
        break;
    }
    // 玻璃上的深字采用炭灰，保留候选窗已经校准的深色。
    vec3 darkText = inputBase > 0.0 ? vec3(0.048, 0.054, 0.067) : vec3(0.094, 0.106, 0.133);
    vec3 dark = darkText * ink.a + 0.36 * (ink.rgb - floorValue);
    if (panel.a > 0.0) {
        dark = mix(panel.rgb, darkText, panel.a);
        coverage = 1.0;
    } else if (label.z > label.x) {
        // 按统一底色分离文字与高亮，保持 Qt 原始覆盖率，连最淡的一圈字边也一起变色。
        vec4 tint = (solidSelections || launcher) ? labelTint(label) : vec4(0.0);
        if (launcher && tint.a < 0.97) tint = vec4(0.0);
        if (tint.a >= 0.995 || ink.a <= tint.a + 0.5 / 255.0) return ink;
        under = under * (1.0 - tint.a) + referenceWhite * tint.rgb;
        float stroke = (ink.a - tint.a) / (1.0 - tint.a);
        dark = mix(tint.rgb, darkText, stroke);
        coverage = 1.0 - smoothstep(0.15, 0.35, chroma);
    } else if (solidSelections) {
        // 已知布局之外是开关、选中块和玻璃高光。旧宿主未提交布局时才按周围像素估算。
        if (labelCount > 0 && labelCount < 160) return ink;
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
                float stroke = (ink.a - tint.a) / (1.0 - tint.a);
                dark = mix(tint.rgb, darkText, stroke);
            }
        }
    }

    // 5. 在当前输出的亮度范围内判断局部明暗，保留启动器图标及其抗锯齿边缘。
    if (isBrightBackdrop(under)) {
        if (launcher && label.z == 0.0 && (textureOffset(sampler, texcoord0, ivec2(1, 0)).a >= 0.97 ||
                         textureOffset(sampler, texcoord0, ivec2(-1, 0)).a >= 0.97 ||
                         textureOffset(sampler, texcoord0, ivec2(0, 1)).a >= 0.97 ||
                         textureOffset(sampler, texcoord0, ivec2(0, -1)).a >= 0.97)) return ink;
        // 只替换前景颜色，不再二次加粗半透明笔画或改变字形透明度。
        ink.rgb = mix(ink.rgb, dark, coverage);
    }
    return ink;
}

/**
 * 二维三角形精确有符号距离（内部为负，外部为正），用于顶边液态猫耳与内耳柔角。
 */
float sdTriangle(vec2 p, vec2 p0, vec2 p1, vec2 p2) {
    vec2 e0 = p1 - p0, e1 = p2 - p1, e2 = p0 - p2;
    vec2 v0 = p - p0, v1 = p - p1, v2 = p - p2;
    vec2 pq0 = v0 - e0 * clamp(dot(v0, e0) / max(dot(e0, e0), 1e-5), 0.0, 1.0);
    vec2 pq1 = v1 - e1 * clamp(dot(v1, e1) / max(dot(e1, e1), 1e-5), 0.0, 1.0);
    vec2 pq2 = v2 - e2 * clamp(dot(v2, e2) / max(dot(e2, e2), 1e-5), 0.0, 1.0);
    float s = sign(e0.x * e2.y - e0.y * e2.x);
    vec2 d = min(min(
        vec2(dot(pq0, pq0), s * (v0.x * e0.y - v0.y * e0.x)),
        vec2(dot(pq1, pq1), s * (v1.x * e1.y - v1.y * e1.x))),
        vec2(dot(pq2, pq2), s * (v2.x * e2.y - v2.y * e2.x)));
    return -sqrt(d.x) * sign(d.y);
}

/**
 * 多项式平滑并集，让猫耳根部以液态圆弧无缝融进玻璃上沿。
 */
float smin(float a, float b, float k) {
    float h = max(k - abs(a - b), 0.0) / k;
    return min(a, b) - h * h * k * 0.25;
}

/**
 * 在 adapt() 早退之外叠加右上猫耳、顶边流光与首行上边距内的微光猫眼。
 * @param adaptedInk adapt() 处理后的预乘前景颜色
 * @param pixel 相对候选窗模糊玻璃左上角的逻辑坐标（阴影区为负值）
 * @return 叠加 D 装饰后的预乘颜色
 */
vec4 overlayCandidateFx(vec4 adaptedInk, vec2 pixel) {
    if (inputBase <= 0.0 || !any(greaterThan(accent, vec3(0.0)))) return adaptedInk;
    vec4 outCol = adaptedInk;

    // 0. 跨行弹性滑动的嘿咻滚珠（仅在宿主发布行位置时激活）。
    if (imeBead.x > 0.0 && pixel.x >= 4.5 && pixel.x <= 20.5 && abs(pixel.y - imeBead.x) <= 18.0) {
        outCol = drawBead(outCol, pixel, imeBead.x, imeFx.z, imeBead.y, imeFx.w);
    }

    // 1. 右上液态玻璃猫耳（完全落在顶部 16px ShadowMargin 内）。
    if (imeEars.x > 0.01 && pixel.y >= -16.0 && pixel.y < 0.5
        && pixel.x >= extent.x - 86.0 && pixel.x <= extent.x - 6.0) {
        float hL = max(0.0, min(14.0, imeEars.x * 13.5) - abs(imeEars.y) * 2.0);
        float hR = max(0.0, min(14.0, imeEars.x * 13.5) - abs(imeEars.z) * 2.0);
        float cxL = extent.x - 62.8 + imeEars.y * 3.0;
        float cxR = extent.x - 29.2 - imeEars.z * 3.0;
        float tr = 2.4;
        float dL = hL > 0.5
            ? sdTriangle(pixel, vec2(cxL - 11.0, 0.0), vec2(cxL + 11.0, 0.0), vec2(cxL, -max(0.5, hL - tr))) - tr
            : 100.0;
        float dR = hR > 0.5
            ? sdTriangle(pixel, vec2(cxR - 11.0, 0.0), vec2(cxR + 11.0, 0.0), vec2(cxR, -max(0.5, hR - tr))) - tr
            : 100.0;
        // 玻璃本体位于 pixel.y >= 0，故本体有符号距离为 -pixel.y（内部为负）。
        float dOuter = smin(min(dL, dR), -pixel.y, 3.6);
        float fadeEdge = smoothstep(0.5, -0.5, pixel.y);
        float bodyMask = (1.0 - smoothstep(-0.55, 0.55, dOuter)) * fadeEdge;
        if (bodyMask > 0.002) {
            float sx = clamp(pixel.x, 4.0, extent.x - 4.0);
            vec2 bgUv = vec2(sx * sampleScale.x, 1.0 - 2.5 * sampleScale.y);
            vec3 under = textureLod(backdrop, bgUv, 0.0).rgb;
            bool isLight = dot(under * under, vec3(0.2126, 0.7152, 0.0722)) > lumaThreshold;
            vec3 baseTone = clamp(under / max(referenceWhite, 0.001), 0.0, 1.0);
            vec3 glassTint = isLight ? mix(baseTone, vec3(0.96, 0.98, 1.0), 0.52)
                                     : mix(baseTone, vec3(0.08, 0.10, 0.10), 0.56);
            glassTint = mix(glassTint, accent, 0.14);
            float bodyA = (isLight ? 0.80 : 0.72) * bodyMask;
            vec4 earSrc = vec4(glassTint * bodyA, bodyA);

            // 内耳随流光抵达脉冲微亮。
            float dInL = hL > 4.2
                ? sdTriangle(pixel, vec2(cxL - 4.8, -0.6), vec2(cxL + 4.8, -0.6), vec2(cxL, -max(1.5, hL - 3.6))) - 0.8
                : 100.0;
            float dInR = hR > 4.2
                ? sdTriangle(pixel, vec2(cxR - 4.8, -0.6), vec2(cxR + 4.8, -0.6), vec2(cxR, -max(1.5, hR - 3.6))) - 0.8
                : 100.0;
            float inMask = (1.0 - smoothstep(-0.5, 0.6, min(dInL, dInR))) * fadeEdge;
            float inVis = min(smoothstep(4.2, 9.5, hL), 1.0) * step(dInL, dInR)
                        + min(smoothstep(4.2, 9.5, hR), 1.0) * (1.0 - step(dInL, dInR));
            vec3 inTone = mix(accent, vec3(1.0), isLight ? 0.20 : 0.36);
            float inA = inMask * inVis * (0.42 + 0.24 * imeEars.w);
            earSrc = vec4(inTone * inA, inA) + earSrc * (1.0 - inA);

            // 外缘高光勾边。
            float rimMask = (1.0 - smoothstep(0.0, 1.35, abs(dOuter))) * fadeEdge;
            float rimA = (isLight ? 0.86 : 0.56) * rimMask;
            earSrc = vec4(vec3(rimA), rimA) + earSrc * (1.0 - rimA);
            outCol = earSrc + outCol * (1.0 - earSrc.a);
        }
    }

    // 2. 顶边壁纸色流光：打字时从左拼音滑向右上猫耳根部。
    if (imeFx.x >= 0.0 && imeFx.x < 1.0 && pixel.y >= -1.5 && pixel.y <= 2.5
        && pixel.x >= 12.0 && pixel.x <= extent.x - 12.0) {
        float p = imeFx.x;
        float e = p * p * (3.0 - 2.0 * p);
        float headX = mix(18.0, extent.x - 24.0, e);
        float tailX = max(14.0, headX - (28.0 * sin(3.14159265 * p) + 6.0));
        float dx = max(tailX - pixel.x, max(pixel.x - headX, 0.0));
        float dLine = length(vec2(dx, pixel.y - 0.6));
        float streakA = (1.0 - smoothstep(0.35, 1.65, dLine)) * sin(3.14159265 * p) * 0.88;
        if (streakA > 0.002) {
            vec2 bgUv = vec2(clamp(pixel.x, 4.0, extent.x - 4.0) * sampleScale.x, 1.0 - 2.5 * sampleScale.y);
            vec3 under = textureLod(backdrop, bgUv, 0.0).rgb;
            bool isLight = dot(under * under, vec3(0.2126, 0.7152, 0.0722)) > lumaThreshold;
            vec3 sCol = isLight ? accent : mix(accent, vec3(1.0), 0.45);
            vec4 sSrc = vec4(sCol * streakA, streakA);
            outCol = sSrc + outCol * (1.0 - sSrc.a);
        }
    }

    // 3. 流光主题内框留白 5，首行文字上边距 6。双眼固定在这里，长词和整行高亮都不会挤走它们。
    if (imeEars.x > 0.18 && pixel.y >= 5.0 && pixel.y < 11.0
        && pixel.x >= extent.x - 58.0 && pixel.x <= extent.x - 34.0) {
        vec2 center = vec2(extent.x - 46.0, 8.0);
        vec2 eye = pixel - center;
        eye.x -= eye.x < 0.0 ? -7.5 : 7.5;
        float ry = max(0.55, 2.35 * imeFx.y);
        float distanceToEye = length(eye / vec2(3.1, ry));
        float visible = smoothstep(0.18, 0.72, imeEars.x);
        float alpha = (1.0 - smoothstep(0.78, 1.28, distanceToEye)) * visible * 0.92;
        if (alpha > 0.002) {
            // 高亮条自带颜色，不能按亮度判断这里是否有文字。两只眼睛共用同一底色。
            vec2 uv = (center - windowBox.xy) / windowBox.zw;
            vec3 source = textureLod(sampler, vec2(uv.x, 1.0 - uv.y), 0.0).rgb;
            vec3 eyeCol = mix(accent, vec3(1.0), 0.70);
            if (!candidateHighlight(source)) {
                vec2 bgUv = center * sampleScale;
                vec3 under = textureLod(backdrop, vec2(bgUv.x, 1.0 - bgUv.y), 0.0).rgb;
                if (dot(under * under, vec3(0.2126, 0.7152, 0.0722)) > lumaThreshold)
                    eyeCol = mix(accent, vec3(0.08, 0.12, 0.18), 0.25);
            }
            vec4 eyeSrc = vec4(eyeCol * alpha, alpha);
            if (imeFx.y > 0.45) {
                float glint = (1.0 - smoothstep(0.35, 0.95, length(eye + vec2(0.9, 0.8)))) * visible * 0.90;
                eyeSrc = vec4(glint) + eyeSrc * (1.0 - glint);
            }
            outCol = eyeSrc + outCol * (1.0 - eyeSrc.a);
        }
    }

    return outCol;
}

void main() {
    vec2 pixel = windowBox.xy + vec2(texcoord0.x, 1.0 - texcoord0.y) * windowBox.zw;
    vec4 ink = adapt(texture(sampler, texcoord0), pixel);
    ink = overlayCandidateFx(ink, pixel);
    if (sectionCount > 0 && panelFocus < 0.999) ink *= clamp(panelFocus, 0.5, 1.0);
    vec4 color = sourceEncodingToNitsInDestinationColorspace(ink);
    fragColor = nitsToDestinationEncoding(adjustSaturation(color) * modulation);
}
