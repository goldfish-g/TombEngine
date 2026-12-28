#pragma once
#include <SimpleMath.h>
#include "Renderer/ConstantBuffers/ShaderLight.h"
#include "Renderer/ConstantBuffers/ShaderFogBulb.h"
#include "Renderer/RendererEnums.h"
#include "Specific/level.h"

namespace TEN::Renderer::ConstantBuffers
{
	struct alignas(16) CCameraMatrixBuffer
	{
		Matrix ViewProjection;
		//--
		Matrix View;
		//--
		Matrix Projection;
		//--
		Matrix InverseView;
		//--
		Matrix InverseProjection;
		//--
		Matrix DualParaboloidView;
		//--
		Vector4 CamPositionWS;
		//--
		Vector4 CamDirectionWS;
		//--
		Vector2 ViewSize;
		Vector2 InvViewSize;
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
		Vector4 FogColor;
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
		ShaderFogBulb FogBulbs[MAX_FOG_BULBS_DRAW];
		//--
		int MadeFor = g_Level.MadeFor;
		float LightLimit = (g_Level.MadeFor < MADE_FOR_2_0) ? 0.5f : 1.0f; // Before 2.0, a light could add half of what it can since.
		float OldSpotLight = (g_Level.MadeFor < MADE_FOR_1_7) ? 1.0f : 0.0f;
		float OldSpotShine = (g_Level.MadeFor < MADE_FOR_1_10) ? 1.0f : 0.0f;
	};
}

