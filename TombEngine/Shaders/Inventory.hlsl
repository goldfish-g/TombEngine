#include "./CBCamera.hlsli"
#include "./CBObjects.hlsli"
#include "./Blending.hlsli"
#include "./VertexInput.hlsli"
#include "./ShaderLight.hlsli"
#include "./AnimatedTextures.hlsli"
#include "./VertexEffects.hlsli"
#include "./Materials.hlsli"

struct PixelShaderInput
{
	float4 Position: SV_POSITION;
	float3 Normal: NORMAL0;
	float3 WorldPosition : POSITION;
	float2 UV: TEXCOORD;
	float4 Color: COLOR;
    float Sheen : SHEEN;
    float3 Tangent : TANGENT;
    float3 Binormal : BINORMAL;
    float3 FaceNormal : NORMAL1;
};

struct PixelShaderOutput
{
    float4 Color : SV_Target0;
    float4 Emissive : SV_Target1;
};
    
Texture2D Texture : register(t0);
Texture2D NormalTexture : register(t1);

PixelShaderInput VS(VertexShaderInput input)
{
	PixelShaderInput output;

    // Inventory always draws a single moveable in Objects[0]; pick the world transform via
    // the unified Skinned flag (0=Static no bones, 1=Rigid single bone, 2=Full blend, 3=Classic).
    float4x4 world;
    if (Skinned == 0)
    {
        world = Objects[0].World;
    }
    else if (Skinned == 1)
    {
        world = mul(Bones[input.BoneIndex[0]], Objects[0].World);
    }
    else
    {
        float4x4 blended = BlendBoneMatrices(input, Skinned == 3);
        world = mul(blended, Objects[0].World);
    }

	output.Position = mul(mul(float4(input.Position, 1.0f), world), ViewProjection);
    output.Normal = (mul(input.Normal.xyz, (float3x3) world).xyz);
    output.Tangent = normalize(mul(input.Tangent.xyz, (float3x3) world).xyz);
    output.Binormal = SafeNormalize(mul(cross(input.Normal.xyz, input.Tangent.xyz), (float3x3) world).xyz);
    output.Color = input.Color;
    output.UV = GetUVPossiblyAnimated(input.UV, DecodeIndexInPoly(input.Effects), DecodeAnimationFrameOffset(input.AnimationFrameOffsetIndexHash));
    output.WorldPosition = (mul(float4(input.Position, 1.0f), world).xyz);
    output.Sheen = DecodeSheen(input.Effects);
    output.FaceNormal = normalize(mul(input.FaceNormal.xyz, (float3x3) world).xyz);
    
	return output;
}

// Up to 1.10, items in the menus had a grain.
float3 AddNoise1_10(float3 color, float3 normal)
{
    float3 noise = SimplexNoise(color);
    float3 grain;
    grain.x = lerp(color.x, noise.x, dot(normal.xy, noise.xy)) * 0.9f;
    grain.y = lerp(color.y, noise.y, dot(normal.xz, noise.xz)) * 0.75f;
    grain.z = lerp(color.z, noise.z, dot(normal.yz, noise.yz)) * 0.8f;
    return lerp(color, grain, dot(color.xy, color.yz) * 0.3f);
}

PixelShaderOutput PS(PixelShaderInput input) : SV_TARGET
{
	if (Animated && Type == 1)
        input.UV = CalculateUVRotate(input.UV, 0);
	
    PixelShaderOutput output;
    
    float4 tex = Texture.Sample(AnisotropicClampSampler, input.UV);
    float3 baseColor = tex.xyz * ModulateColor(Objects[0].Color.xyz);
    float3 pos = normalize(input.WorldPosition);

    output.Color = float4(baseColor, tex.w * Objects[0].Color.w);

    DoAlphaTest(output.Color);
    
    float4 ORSH = ORSHTexture.Sample(AnisotropicClampSampler, input.UV);
    float ambientOcclusion = ORSH.x;
    float roughness = ORSH.y;
    float specular = ORSH.z;
	
    float3 emissive = EmissiveTexture.Sample(AnisotropicClampSampler, input.UV).xyz * GetEmissiveIntensity();
	
    float3x3 TBN = float3x3(input.Tangent, input.Binormal, input.Normal);
    float3 normal = UnpackNormalMap(NormalTexture.Sample(AnisotropicClampSampler, input.UV));
    normal = normalize(mul(normal, TBN));
    
    // Material effects
    output.Color.xyz = CalculateReflections(input.WorldPosition, output.Color.xyz, normal, specular);

    ShaderLight l;
    l.Intensity = 0.3f;
    l.Shine = l.Intensity;
    l.Type = LT_SUN;
    l.Direction = normalize(float3(-1.0f, -0.707f, -0.5f));
    // Up to 1.10, a yellow light, whatever the item's.
    l.Color.xyz = (MadeFor < MADE_FOR_1_11) ? float3(1.0f, 1.0f, 0.5f) : ModulateColor(Objects[0].AmbientLight.xyz);

    // Up to 1.9, the shine took the normal as it came, as long as the item was large on the screen: here as large as on
    // a screen of 1080 lines (ViewSize is 0 for items not placed by pixels, whose size is that of the item alone).
    float3 shineNormal = normal;
    if (MadeFor < MADE_FOR_1_10)
        shineNormal = input.Normal * ((ViewSize.y > 0.0f) ? (1.8f / min(ViewSize.x / 800.0f, ViewSize.y / 600.0f)) : 1.0f);

    float3 lighting = DoDirectionalLight(pos, normal, l);
    lighting += DoSpecularSun(shineNormal, l, input.Sheen, specular, roughness);
    // Up to 1.0.7, the light had no strength, and there was no grain.
    if (MadeFor < MADE_FOR_1_0_8)
        lighting = float3(0.0f, 0.0f, 0.0f);
    lighting += emissive;

     // Emissive material
    // Up to 1.10, see-through parts were lit as much as others. Up to 1.9, the grain came from colors above 1 too.
    output.Color.xyz += lighting * ((MadeFor < MADE_FOR_1_11) ? 1.0f : output.Color.a);
    if (MadeFor >= MADE_FOR_1_10)
        output.Color.xyz = saturate(output.Color.xyz);
    if (MadeFor >= MADE_FOR_1_0_8 && MadeFor < MADE_FOR_1_11)
        output.Color.xyz = saturate(AddNoise1_10(output.Color.xyz, normal));
    
    output.Emissive = float4(emissive, 1.0f);
	
	output.Color.xyz = GammaCorrection(output.Color.xyz);
    return output;
}
