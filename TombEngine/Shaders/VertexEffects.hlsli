#include "./Math.hlsli"

#define WIBBLE_FRAME_PERIOD 64.0f

static float DecodeGlow(uint effect)
{
    return float((effect >> 0) & 255) / 255.0f;
}

static float DecodeMove(uint effect)
{
    return float((effect >> 8) & 255) / 255.0f;
}

static float DecodeWeight(uint effect)
{
    return float((effect >> 24) & 1);
}

// A mesh's color above 1 is stored as half of it, with this bit (Renderer::PackMeshColor).
static float DecodeColorScale(uint effect)
{
    return ((effect >> 27) & 1) ? 2.0f : 1.0f;
}

static int DecodeIndexInPoly(uint effect)
{
    return int((effect >> 25) & 3);
}

static float DecodeSheen(uint effect)
{
    return float((effect >> 16) & 255) / 255.0f;
}

static int DecodeAnimationFrameOffset(uint animationFrameOffsetIndexHash)
{
    return int((animationFrameOffsetIndexHash >> 24) & 255);
}

static int DecodeHash(uint animationFrameOffsetIndexHash)
{
    return int(animationFrameOffsetIndexHash & 255);
}

float Wibble(uint effect, int hash)
{
    float glow = DecodeGlow(effect);
    float move = DecodeMove(effect);
    
    float enabled = (glow + move) > 0.0f ? 1.0f : 0.0f;
    
    float phaseOffset = (float) hash * (1.0f / 256.0f);
    
    float phase = frac(InterpolatedFrame / WIBBLE_FRAME_PERIOD + phaseOffset);

    float wibble = sin(phase * PI2); // [-1,1]
    return wibble * enabled;
}

float GetWaterEffectDepthFactor(float3 position, float3 cameraPosition, float effectDepth)
{
    float depth = max(0.0f, position.y - cameraPosition.y);
    return saturate(depth / max(effectDepth, 1.0f));
}

// Before 2.0, what is behind the surface of water swayed by its place on the screen, as much near as far.
float2 GetWaterRefraction1_11(float4 screenPos)
{
    float factor = InterpolatedFrame + (screenPos.x / screenPos.w) * 320.0f;
    return float2(sin(factor * PI / 20.0f), cos(factor * PI / 20.0f)) * (screenPos.z / 1024.0f) * 4.0f;
}

// strength: 0.5 for a color that ModulateColor doubles.
float3 Glow(float3 color, uint effect, float wibble, float strength = 0.5f)
{
    float glow = DecodeGlow(effect);

    float shouldGlow = step(0.0f, glow);
    float intensity = glow * lerp(-0.5f, 1.0f, wibble * 0.5f + 0.5f) * strength;
    float3 glowEffect = float3(intensity, intensity, intensity) * shouldGlow;

    return color + glowEffect;
}

float3 Move(float3 position, uint effect, float wibble)
{
    float move = DecodeMove(effect);
    float weight = DecodeWeight(effect);
    
    float shouldMove = step(0.0f, move) * step(0.0f, weight);
    float offset = wibble * move * weight * 128.0f * shouldMove;

    return position + float3(0.0f, offset, 0.0f);
}