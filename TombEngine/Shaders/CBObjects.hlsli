#ifndef CBOBJECTS_HLSLI
#define CBOBJECTS_HLSLI

#include "./Object.hlsli"

#define INSTANCED_STATIC_MESH_BUCKET_SIZE 100

// Single object constant buffer used by every Objects.hlsl draw. Items draw with
// instance_count=1 and populate Objects[0] + Bones/Skinned at the top. Instanced statics
// fill Objects[0..N-1] and leave Skinned=0; the bone-blend / per-bone-mode branches in the
// shader fall through uniformly because the flag is constant for the entire draw call.
//
// Total budget at MAX_BONES=32, MAX_LIGHTS_PER_ITEM=8, BUCKET_SIZE=100:
//   2048 (Bones) + 128 (BoneLightModes) + 16 (Skinned+pad) + 100*624 (Objects) = 64592 B,
//   inside the 65536 B cbuffer ceiling.
cbuffer CBObjects : register(b3)
{
    float4x4 Bones[MAX_BONES];
    int4     BoneLightModes[MAX_BONES / 4]; // packed per-bone LightMode values
    int      Skinned;                       // 0=not skinned (statics), 1=skinned, 2=classic blend
    int      CBObjects_Padding0;
    int      CBObjects_Padding1;
    int      CBObjects_Padding2;
    Object   Objects[INSTANCED_STATIC_MESH_BUCKET_SIZE];
};

// Reads the bones where they are: given to a function, all of them would be copied for each vertex
// in the browser, whose shader compiler leaves such copies in.
float4x4 BlendBoneMatrices(VertexShaderInput input, bool onlyRotation)
{
	if (onlyRotation)
	{
		float4 blendedQuat = float4(0, 0, 0, 0);
		float3 blendedTranslation = float3(0, 0, 0);

		[unroll]
		for (int i = 0; i < MAX_BONE_WEIGHTS; ++i)
		{
			float w = float(input.BoneWeight[i]) / 255.0f;
			int index = input.BoneIndex[i];
			float4x4 bone = Bones[index];

			float3x3 rot = (float3x3)bone;
			float4 q = RotationMatrixToQuaternion(rot);

			// Ensure shortest path for interpolation (flip if dot < 0)
			float dotPrev = dot(blendedQuat, q);
			q *= sign(dotPrev + 1e-5f); // Avoid zero dot product flip

			blendedQuat += q * w;
		}

		blendedQuat = normalize(blendedQuat);
		float3x3 finalRot = QuaternionToRotationMatrix(blendedQuat);

		float4x4 result = float4x4(
			float4(finalRot[0], 0.0f),
			float4(finalRot[1], 0.0f),
			float4(finalRot[2], 0.0f),
			float4(Bones[input.BoneIndex[0]][3].xyz, 1.0f)
		);

		return result;
	}
	else
	{
		float totalWeight = 0.0f;
		[unroll]
		for (int i = 0; i < MAX_BONE_WEIGHTS; ++i)
			totalWeight += float(input.BoneWeight[i]) / 255.0f;

		// Avoid divide-by-zero and excessive weights
		if (totalWeight < EPSILON)
			return Bones[input.BoneIndex[0]];

		float4x4 blendedMatrix = (float4x4)0;

		[unroll]
		for (int i = 0; i < MAX_BONE_WEIGHTS; ++i)
		{
			float w = (float(input.BoneWeight[i]) / 255.0f) / totalWeight; // Normalize weights
			blendedMatrix += Bones[input.BoneIndex[i]] * w;
		}

		// Remove artifacts
		blendedMatrix[0].w = 0.0f;
		blendedMatrix[1].w = 0.0f;
		blendedMatrix[2].w = 0.0f;
		blendedMatrix[3].w = 1.0f;

		return blendedMatrix;
	}
}

#endif // CBOBJECTS_HLSLI
