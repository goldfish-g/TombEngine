#ifndef CBCAMERASHADER
#define CBCAMERASHADER

#include "./Math.hlsli"

// MadeFor: minor * 10 + patch of TombEngine 1.x for a converted level (Specific/level.h), which is lit as that version did it.
#define MADE_FOR_1_0_8 8
#define MADE_FOR_1_1   10
#define MADE_FOR_1_7   70
#define MADE_FOR_1_7_1 71
#define MADE_FOR_1_8   80
#define MADE_FOR_1_9_2 92
#define MADE_FOR_1_10  100
#define MADE_FOR_1_11  110
#define MADE_FOR_2_0   200

cbuffer CBCamera : register(b0)
{
    float4x4 ViewProjection;
	//--
    float4x4 View;
	//--
    float4x4 Projection;
	//--
    float4x4 InverseView;
	//--
    float4x4 InverseProjection;
	//--
    float4x4 DualParaboloidView;
	//--
    float4 CamPositionWS;
	//--
	float4 CamDirectionWS;
	//--
	float2 ViewSize;
	float2 InvViewSize;
	//--
	unsigned int Frame;
	unsigned int RoomNumber;
	unsigned int CameraUnderwater;
	int Hemisphere;
	//--
	int AmbientOcclusion;
	int AmbientOcclusionExponent;
	float AspectRatio;
	float TanHalfFOV;
	//--
	float4 FogColor;
	//--
	float FogMinDistance;
	float FogMaxDistance;
	float NearPlane;
	float FarPlane;
	//--
    int RefreshRate;
    int NumFogBulbs;
    float InterpolatedFrame;
    float Gamma;
	//--
	ShaderFogBulb FogBulbs[MAX_FOG_BULBS];
	//--
	int MadeFor; // The TombEngine the level was made for, see MADE_FOR_2_0.
	float LightLimit; // What one point or spot light can add to a color, before ModulateColor.
	float OldSpotLight; // 1 where spot lights have their formula from before 1.7, 0 otherwise.
	float OldSpotShine; // 1 where their shine has its formula from before 1.10, 0 otherwise.
};

#endif