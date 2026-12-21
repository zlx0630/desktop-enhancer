#version 140
#include "colormanagement.glsl"
uniform sampler2D sampler;
uniform vec4 modulation;
uniform float animationProgress;
in vec2 texcoord0;
out vec4 fragColor;

void main()
{
    // 在壁纸纹理内部缩放，避免高分屏画面越过相邻屏幕的边界。
    float amount = 4.0 * animationProgress * (1.0 - animationProgress);
    vec2 uv = (texcoord0 - 0.5) * (1.0 - 0.014 * amount) + 0.5;
    vec2 d = vec2(1.55 * amount) / vec2(textureSize(sampler, 0));
    vec4 color = texture(sampler, uv) * 0.32;
    color += (texture(sampler, uv + d) + texture(sampler, uv - d)
        + texture(sampler, uv + vec2(-d.x, d.y)) + texture(sampler, uv + vec2(d.x, -d.y))) * 0.17;
    color.rgb *= 1.0 - 0.055 * amount;
    fragColor = nitsToDestinationEncoding(sourceEncodingToNitsInDestinationColorspace(color) * modulation);
}
