#include "deferredVRT_restirCommon.hlsl"

cbuffer CB0 : register(b0)
{
	float4x4 InvViewProjectionMatrix;
	uint2 ViewportSize;
	uint TexIdNormal;
	uint TexIdDepth;
	uint RayCount;
	uint FrameCounter;
	uint Padding0;
	uint Padding1;
};

cbuffer SkyParamsBuffer : register(b1)
{
	SkyParams Sky;
}

SamplerState LinearSampler : register(s0);

StructuredBuffer<DeferredVrtRayResult> RayResults : register(t0);
RWStructuredBuffer<DeferredVrtAccumulatedResult> AccumulatedResults : register(u0);
RWStructuredBuffer<DeferredVrtReservoir> Reservoirs : register(u1);

[numthreads(8, 8, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
	uint2 pixel = DTid.xy;
	if (any(pixel >= ViewportSize))
		return;

	uint pixelIndex = PixelIndex(pixel, ViewportSize);
	DeferredVrtReservoir reservoir = DeferredVrtEmptyReservoir();

	float3 normal = LoadDeferredVrtNormal(pixel, ViewportSize, TexIdNormal);
	if (all(normal == float3(0, 0, 0)))
	{
		// Background: no rays were traced, fully occluded
		AccumulatedResults[pixelIndex].radianceOcclusion = float4(0, 0, 0, RayCount);
		Reservoirs[pixelIndex] = reservoir;
		return;
	}

	// Same origin the rays were traced from
	float depth = LoadDeferredVrtDepth(pixel, ViewportSize, TexIdDepth);
	float3 origin = ReconstructDeferredVrtWorldPosition(pixel, ViewportSize, depth, InvViewProjectionMatrix) + normal;

	// Plain sum, used for occlusion (and as reference output when ReSTIR is disabled)
	float4 sum = 0;

	for (uint r = 0; r < RayCount; r++)
	{
		DeferredVrtRayResult rayResult = RayResults[pixelIndex * RayCount + r];
		uint info = rayResult.packedRadianceInfo.y >> 16;
		bool hit = (info & DEFERRED_VRT_RESULT_HIT) != 0;
		float3 direction = UnpackDirection(rayResult.packedDirection);

		float3 radiance = SanitizeRadiance(hit ? UnpackRadianceHalf3(rayResult.packedRadianceInfo) : DeferredVrtSkyRadiance(direction, Sky, LinearSampler));
		sum += float4(radiance, hit ? 1.0f : 0.0f);

		// RIS weight p^/p = luminance * cos / (cos / PI); the cosine cancels exactly for cosine-weighted rays
		float weight = DeferredVrtPi * RestirLuminance(radiance);

		if (RestirStream(reservoir, weight, RestirRandom(pixel, FrameCounter, r)))
		{
			reservoir.samplePos = hit ? origin + direction * rayResult.hitT : direction;
			reservoir.sampleInfo = hit ? (info & DEFERRED_VRT_RESULT_SAMPLE_MASK) : DEFERRED_VRT_SAMPLE_SKY;
			reservoir.packedRadiance = PackRadianceHalf3(radiance);
		}
		reservoir.M += 1.0f;
	}

	AccumulatedResults[pixelIndex].radianceOcclusion = sum;
	Reservoirs[pixelIndex] = reservoir;
}
