#pragma once

#ifdef SKINNED

#if defined(INSTANCED) || defined(GRASS_INSTANCED)
#error SKINNED cannot be combined with instancing
#endif

// Uploaded transposed, like InstancingBuffer, so mul(v, M) matches the CPU palette.
StructuredBuffer<float4x4> BonesBuffer : register(t1);
StructuredBuffer<float4x4> PreviousBonesBuffer : register(t2);

#define SKINNING_VS_INPUT \
	uint4 boneIndices : BLENDINDICES; \
	float4 boneWeights : BLENDWEIGHT;

static const float4x4 SkinningIdentity = float4x4(1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1);

float4x4 GetSkinMatrix(uint4 indices, float4 weights)
{
	// All-zero weights mark vertices without bone assignments, which stay in bind pose.
	if (dot(weights, float4(1, 1, 1, 1)) <= 0)
		return SkinningIdentity;

	return BonesBuffer[indices.x] * weights.x + BonesBuffer[indices.y] * weights.y
		+ BonesBuffer[indices.z] * weights.z + BonesBuffer[indices.w] * weights.w;
}

float4x4 GetPreviousSkinMatrix(uint4 indices, float4 weights)
{
	if (dot(weights, float4(1, 1, 1, 1)) <= 0)
		return SkinningIdentity;

	return PreviousBonesBuffer[indices.x] * weights.x + PreviousBonesBuffer[indices.y] * weights.y
		+ PreviousBonesBuffer[indices.z] * weights.z + PreviousBonesBuffer[indices.w] * weights.w;
}

#endif
