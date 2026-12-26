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
uniform vec2 extent;
uniform vec2 sampleScale;
uniform float inputBase;
uniform float candidateThreshold;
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

vec4 adapt(vec4 ink, vec2 pixel) {
    // 1. 只处理玻璃内部的字形和单色符号，窗口缩略图保持原始画面。
    if (ink.a < 0.075 || any(lessThan(pixel, vec2(0.0))) || any(greaterThanEqual(pixel, extent))) return ink;
    if ((pixel.x >= icons.x && pixel.x < icons.y) || (pixel.x >= icons.z && pixel.x < icons.w)) return ink;
    if (all(greaterThanEqual(pixel, preview.xy)) && all(lessThan(pixel, preview.xy + preview.zw))) return ink;
    if (all(greaterThanEqual(pixel, selection.xy)) && all(lessThan(pixel, selection.xy + selection.zw))) return ink;

    // 仅识别流光主题的两种高亮，缺少壁纸主色时沿用主题。普通候选字与翻页按钮不参与染色。
    vec2 uv = pixel * sampleScale;
    uv.y = 1.0 - uv.y;
    bool themed = any(greaterThan(accent, vec3(0.0)));
    // 流光主题右下角的两个翻页按钮各宽 22 像素，连同内边距保留原有的图标明暗处理。
    bool candidateText = inputBase > 0.0 && (pixel.x < extent.x - 50.0 || pixel.y < extent.y - 32.0);
    if (themed && inputBase > 0.0) {
        if (candidateHighlight(ink.rgb))
            return candidateSelection(ink, ink.g - ink.r);
        // 不透明笔画会盖住选中底色。沿同一行取左侧留白，避开标记和序号，普通白字继续按背景反色。
        if (candidateText && ink.a >= 0.99) {
            float marginX = (16.0 - windowBox.x) / windowBox.z;
            vec3 margin = textureLod(sampler, vec2(marginX, texcoord0.y), 0.0).rgb;
            if (candidateHighlight(margin)) return ink;
        }
    }

    // 2. 候选窗离开特效时自带黑色安全底。预乘颜色不变，仅抵消底图贡献的透明度。
    float peak = max(ink.r, max(ink.g, ink.b));
    // DashboardGlass 使浅字略微透光。保留应用图标的不透明亮部及其内部渐变。
    if (launcher && ink.a >= 0.97) return ink;
    // 启动器原生蒙层同样保留为失效回退，接管后保留少许遮光区分各组。
    float base = launcher ? 0.38 : inputBase;
    if (base > 0.0) ink.a = max(peak, (ink.a - base) / (1.0 - base));
    if (ink.a < 0.075) return ink;
    float floorValue = min(ink.r, min(ink.g, ink.b));
    float chroma = (peak - floorValue) / ink.a;
    // 候选字边缘的透明度已经表示笔画覆盖率。浅底反色时只排除接近透明的像素，避免二次削薄。
    float coverage = candidateText ? smoothstep(0.0, 0.04, floorValue) : smoothstep(0.18, 0.48, floorValue);
    coverage *= 1.0 - smoothstep(0.23, 0.46, chroma);
    if (coverage <= 0.0) return ink;

    // 3. 底图与边缘共用同一份纹理，局部判断明暗。图标的饱和色和卡片的柔光保持不变。
    vec3 under = texture(backdrop, uv).rgb;
    float luma = dot(under * under, vec3(0.2126, 0.7152, 0.0722));
    float threshold = inputBase > 0.0 ? candidateThreshold : 0.223;
    if (launcher) threshold = 0.35;
    if (luma > threshold) {
        // 浅底上只检查不透明字形。四角都不透光时，再区分实色选中块和密集的浅色笔画。
        if (solidSelections && ink.a >= 0.995) {
            vec4 corners = min(min(textureOffset(sampler, texcoord0, ivec2(-4, -3)),
                                   textureOffset(sampler, texcoord0, ivec2(4, -3))),
                               min(textureOffset(sampler, texcoord0, ivec2(-4, 3)),
                                   textureOffset(sampler, texcoord0, ivec2(4, 3))));
            if (corners.a >= 0.995) {
                if (min(corners.r, min(corners.g, corners.b)) < 0.65) return ink;
                // 四角恰好都落在笔画上时，从字形两侧确认底色，不跨过相邻的日期行。
                if (textureOffset(sampler, texcoord0, ivec2(-7, 0)).a >= 0.995 &&
                    textureOffset(sampler, texcoord0, ivec2(7, 0)).a >= 0.995) return ink;
            }
        }
        // 启动器图标边缘带有抗锯齿。仅对将要反色的浅色像素检查相邻一圈。
        if (launcher && (textureOffset(sampler, texcoord0, ivec2(1, 0)).a >= 0.97 ||
                         textureOffset(sampler, texcoord0, ivec2(-1, 0)).a >= 0.97 ||
                         textureOffset(sampler, texcoord0, ivec2(0, 1)).a >= 0.97 ||
                         textureOffset(sampler, texcoord0, ivec2(0, -1)).a >= 0.97)) return ink;
        vec3 dark = vec3(0.048, 0.054, 0.067) * ink.a + 0.36 * (ink.rgb - floorValue);
        ink.rgb = mix(ink.rgb, dark, coverage);
    }
    return ink;
}

void main() {
    vec2 pixel = windowBox.xy + vec2(texcoord0.x, 1.0 - texcoord0.y) * windowBox.zw;
    vec4 ink = adapt(texture(sampler, texcoord0), pixel);
    vec4 color = sourceEncodingToNitsInDestinationColorspace(ink);
    fragColor = nitsToDestinationEncoding(adjustSaturation(color) * modulation);
}
