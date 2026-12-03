#ifdef __spirv__
[[vk::binding(0, 3)]]
#endif
cbuffer SurfaceFS : register(b0, space3)
{
    float4 viewport_time; // width, height, elapsed seconds, frame index
    float4 params[4];     // params[0].w >= 0 -> solid readback color; params[1].x -> light mode [0..1]
};

float field_height(float2 p, float t)
{
    float r = length(p * float2(0.88f, 1.15f));
    float w1 = sin(p.x * 2.35f + p.y * 1.15f + t * 0.12f) * 0.42f;
    float w2 = cos(p.x * 1.45f - p.y * 2.65f - t * 0.08f) * 0.34f;
    float dome = exp(-r * r * 1.35f) * 1.55f;
    return dome + w1 + w2;
}

float4 ps_main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target0
{
    // params[0].w selects a constant premultiplied color for deterministic readback.
    if (params[0].w >= 0.0f) return params[0];

    float light_mode = saturate(params[1].x);
    float aspect = viewport_time.x / max(viewport_time.y, 1.0f);
    float2 p = (uv - 0.5f) * float2(aspect, 1.0f);
    float t = viewport_time.z;

    // Evaluate smooth scalar harmonic field and analytical gradient for razor-crisp contours.
    float h = field_height(p, t);
    float eps = 0.0025f;
    float gx = (field_height(p + float2(eps, 0.0f), t) - field_height(p - float2(eps, 0.0f), t)) / (2.0f * eps);
    float gy = (field_height(p + float2(0.0f, eps), t) - field_height(p - float2(0.0f, eps), t)) / (2.0f * eps);
    float grad = max(length(float2(gx, gy)), 0.08f);

    float px_world = 1.0f / max(viewport_time.y, 1.0f);

    // Minor topographic iso-contours.
    float freq_minor = 8.5f;
    float f_minor = h * freq_minor;
    float dist_minor = abs(frac(f_minor + 0.5f) - 0.5f) / max(grad * freq_minor * px_world, 0.001f);
    float line_minor = 1.0f - smoothstep(0.45f, 1.45f, dist_minor);

    // Major index contours (every 4th line).
    float freq_major = freq_minor * 0.25f;
    float f_major = h * freq_major;
    float dist_major = abs(frac(f_major + 0.5f) - 0.5f) / max(grad * freq_major * px_world, 0.001f);
    float line_major = 1.0f - smoothstep(0.55f, 1.65f, dist_major);

    // Whisper-subtle architectural coordinate dot grid (every 36px).
    float2 cell = frac(position.xy / 36.0f + 0.5f) - 0.5f;
    float dot_mask = 1.0f - smoothstep(0.025f, 0.055f, length(cell));

    // Gentle radial studio falloff so the centered portal sits cleanly in focus.
    float radial = length((uv - 0.5f) * float2(1.25f, 1.35f));
    float vignette = saturate(1.0f - radial * 0.65f);

    // Linear-space values calibrated for sRGB output: deep carbon (#0D0D10..#18181D) & stone (#ECECF0..#F8F8FA).
    float3 dark_base = lerp(float3(0.0055f, 0.0055f, 0.0068f), float3(0.0135f, 0.0138f, 0.0175f), vignette);
    float3 dark_minor = float3(0.11f, 0.115f, 0.135f);
    float3 dark_major = float3(0.12f, 0.24f, 0.72f);
    float3 dark_col = dark_base;
    dark_col = lerp(dark_col, dark_minor, line_minor * (0.12f + 0.14f * vignette));
    dark_col = lerp(dark_col, dark_major, line_major * (0.14f + 0.16f * vignette));
    dark_col += float3(0.006f, 0.0062f, 0.0078f) * dot_mask * (0.35f + 0.65f * vignette);

    float3 light_base = lerp(float3(0.835f, 0.840f, 0.858f), float3(0.935f, 0.938f, 0.950f), vignette);
    float3 light_minor = float3(0.28f, 0.29f, 0.34f);
    float3 light_major = float3(0.10f, 0.24f, 0.74f);
    float3 light_col = light_base;
    light_col = lerp(light_col, light_minor, line_minor * (0.11f + 0.08f * vignette));
    light_col = lerp(light_col, light_major, line_major * (0.16f + 0.10f * vignette));
    light_col = lerp(light_col, float3(0.24f, 0.25f, 0.30f), dot_mask * 0.09f * (0.4f + 0.6f * vignette));

    float3 rgb = lerp(dark_col, light_col, light_mode);
    return float4(rgb, 1.0f);
}
