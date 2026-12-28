#include "./Blending.hlsli"
#include "./Math.hlsli"
#include "./ShaderLight.hlsli"
#include "./Samplers.hlsli"

#define SHADOW_INTENSITY (0.6f)
#define SHADOW_INTENSITY_1_5 (0.55f)
#define SHADOW_BLUR      (2.0f)

struct Sphere
{
    float3 position;
    float radius;
};

cbuffer ShadowLightBuffer : register(b4)
{
    ShaderLight Light;
    float4x4 LightViewProjections[6];
    int CastShadows;
    int NumSpheres;
    int ShadowMapSize;
    int padding;
    Sphere Spheres[16];
};

Texture2DArray ShadowMap : register(t3);

float2 TexOffset(int u, int v) 
{
    return float2(u * 1.0f / ShadowMapSize, v * 1.0f / ShadowMapSize);
}

//https://gist.github.com/JuanDiegoMontoya/d8788148dcb9780848ce8bf50f89b7bb
int GetCubeFaceIndex(float3 dir)
{
    float x = abs(dir.x);
    float y = abs(dir.y);
    float z = abs(dir.z);
    if (x > y && x > z)
        return 0 + (dir.x > 0 ? 0 : 1);
    else if (y > z)
        return 2 + (dir.y > 0 ? 0 : 1);
    return 4 + (dir.z > 0 ? 0 : 1);
}

float2 GetCubeUVFromDir(int faceIndex, float3 dir)
{
    float2 uv;
    switch (faceIndex)
    {
    case 0:
        uv = float2(-dir.z, dir.y);
        break; // +X
    case 1:
        uv = float2(dir.z, dir.y);
        break; // -X
    case 2:
        uv = float2(dir.x, dir.z);
        break; // +Y
    case 3:
        uv = float2(dir.x, -dir.z);
        break; // -Y
    case 4:
        uv = float2(dir.x, dir.y);
        break; // +Z
    default:
        uv = float2(-dir.x, dir.y);
        break; // -Z
    }
    return uv * .5 + .5;
}

float3 DoBlobShadows(float3 worldPos, float3 lighting)
{
    float shadowFactor = 1.0f;

    for (int i = 0; i < NumSpheres; i++)
    {
        Sphere s = Spheres[i];
        float dist = distance(worldPos, s.position);
        float insideSphere = saturate(1.0f - step(s.radius, dist));
        float radiusFactor = dist / s.radius;
        float factor = (1.0f - saturate(radiusFactor)) * insideSphere;
        shadowFactor -= factor * shadowFactor;
    }

    shadowFactor = saturate(shadowFactor);
    if (MadeFor < MADE_FOR_1_7_1)
        return lighting * saturate(shadowFactor + (MadeFor < MADE_FOR_1_7 ? SHADOW_INTENSITY_1_5 : SHADOW_INTENSITY));

    return lighting * saturate(1.0f - (1.0f - shadowFactor) * (SHADOW_INTENSITY * 0.5f));
}

// Basic PCF filtering: the average of 5 x 5 samples, a texel apart, each filtered between 4 texels.
float SampleShadow(float2 uv, int face, float depth)
{
    float sum = 0.0f;

#ifdef TENWEB_SAMPLE_CMP
    // WebGL can't compare the texels of a color texture by itself. The samples lie a texel apart and share
    // most of theirs: each of the 6 x 6 is read once, with its weight in the sum, instead of 100 reads.
    float2 position = uv * ShadowMapSize - 0.5f;
    float2 corner = floor(position);
    float2 weight = position - corner;
    int2 texel = int2(corner) - int(SHADOW_BLUR);
    const int last = 2 * int(SHADOW_BLUR) + 1;

    for (int y = 0; y <= last; y++)
    {
        float row = 0.0f;
        for (int x = 0; x <= last; x++)
        {
            int2 place = clamp(texel + int2(x, y), 0, ShadowMapSize - 1);
            float isLit = step(depth, ShadowMap.Load(int4(place, face, 0)).r);
            row += isLit * (x == 0 ? 1.0f - weight.x : (x == last ? weight.x : 1.0f));
        }

        sum += row * (y == 0 ? 1.0f - weight.y : (y == last ? weight.y : 1.0f));
    }
#else
    for (float y = -SHADOW_BLUR; y <= SHADOW_BLUR; y += 1.0)
    {
        for (float x = -SHADOW_BLUR; x <= SHADOW_BLUR; x += 1.0)
            sum += ShadowMap.SampleCmpLevelZero(ShadowMapSampler, float3(uv + TexOffset(x, y), face), depth);
    }
#endif

    return sum / ((2.0f * SHADOW_BLUR + 1.0f) * (2.0f * SHADOW_BLUR + 1.0f));
}

// How dark a shadow is: before 2.0, the color of its light counted, and up to 1.5, only the distance to it.
float GetShadowStrength(float3 worldPos, float3 normal)
{
    if (MadeFor < MADE_FOR_1_7)
        return step(distance(worldPos, Light.Position), Light.Out);

    bool ignoreColor = (MadeFor >= MADE_FOR_2_0);
    float strength = 0.0f;
    if (Light.Type == LT_POINT)
        strength = Luma(DoPointLight(worldPos, normal, Light, ignoreColor));
    else if (Light.Type == LT_SPOT)
        strength = Luma(DoSpotLight(worldPos, normal, Light, ignoreColor));

    return ignoreColor ? strength : strength * COLOR_MODULATION_SCALE;
}

// Up to 1.5, the shadow of a point light faded toward the end of its range, that of a spot light toward the edge of its cone.
float GetShadowLight1_5(float3 worldPos, float shadowFactor)
{
    float fade = 0.0f;
    if (Light.Type == LT_SPOT)
    {
        float4 lightClipSpace = mul(float4(worldPos, 1.0f), LightViewProjections[0]);
        fade = saturate(pow(length(lightClipSpace.xy / lightClipSpace.w), 2.2f));
    }
    else
    {
        fade = pow(saturate(distance(worldPos, Light.Position) / Light.Out), 4.0f);
    }

    return saturate(shadowFactor + SHADOW_INTENSITY_1_5 + fade * (1.0f - SHADOW_INTENSITY_1_5));
}

float3 DoShadow(float3 worldPos, float3 normal, float3 lighting, float bias)
{
    if (!CastShadows)
        return lighting;

    if (BlendMode != BLENDMODE_OPAQUE && BlendMode != BLENDMODE_ALPHATEST && BlendMode != BLENDMODE_ALPHABLEND)	
        return lighting;

    // No shadow where the light itself doesn't reach.
    float lightFactor = GetShadowStrength(worldPos, normal);
    if (lightFactor <= 0.0f)
        return lighting;

    float shadowFactor = 1.0f;

    float3 dir = normalize(Light.Position - worldPos);
    float ndot = dot(normal, dir);
    float facingFactor = saturate((ndot - bias) / (1.0f - bias + EPSILON));
    if (MadeFor < MADE_FOR_1_7)
        facingFactor = 1.0f;

    [unroll]
    for (int i = 0; i < 6; i++)
    {
        float4 lightClipSpace = mul(float4(worldPos, 1.0f), LightViewProjections[i]);
        lightClipSpace.xyz /= lightClipSpace.w;

        float insideLightBounds =
            step(-1.0f, lightClipSpace.x) * step(lightClipSpace.x, 1.0f) *
            step(-1.0f, lightClipSpace.y) * step(lightClipSpace.y, 1.0f) *
            step( 0.0f, lightClipSpace.z) * step(lightClipSpace.z, 1.0f);

        if (insideLightBounds > 0.0f)
        {
            lightClipSpace.x = lightClipSpace.x / 2 + 0.5;
            lightClipSpace.y = lightClipSpace.y / -2 + 0.5;

            float shadow = SampleShadow(lightClipSpace.xy, i, lightClipSpace.z);
            shadowFactor = lerp(shadowFactor, shadow, facingFactor * insideLightBounds);
        }
    }

    if (MadeFor < MADE_FOR_1_7)
        return lighting * GetShadowLight1_5(worldPos, shadowFactor);

    return lighting * saturate(1.0f - (1.0f - shadowFactor) * SHADOW_INTENSITY * lightFactor);
}