#include "deferredVRT_restirCommon.hlsl"

cbuffer CB0 : register(b0)
{
	uint2 ViewportSize;
	uint RayIndex;
	uint FrameCounter;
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
	DeferredVrtRayResult rayResult = RayResults[pixelIndex];
	bool background = rayResult.hitInfo == DEFERRED_VRT_BACKGROUND;
	bool hit = rayResult.radianceOcclusion.a > 0.0f && !background;

	float3 radiance = hit ? rayResult.radianceOcclusion.rgb : 0;
	if (!hit && !background)
		radiance = DeferredVrtSkyRadiance(rayResult.radianceOcclusion.rgb, Sky, LinearSampler);

	// Plain average, used for occlusion (and as reference output when ReSTIR is disabled)
	AccumulatedResults[pixelIndex].radianceOcclusion += float4(radiance, rayResult.radianceOcclusion.a);

	DeferredVrtReservoir reservoir = DeferredVrtEmptyReservoir();
	if (RayIndex > 0)
		reservoir = Reservoirs[pixelIndex];

	if (!background)
	{
		// RIS weight p^/p = luminance * cos / (cos / PI); the cosine cancels exactly for cosine-weighted rays
		float weight = DeferredVrtPi * RestirLuminance(radiance);

		if (RestirStream(reservoir, weight, RestirRandom(pixel, FrameCounter, RayIndex)))
		{
			reservoir.samplePos = hit ? rayResult.hitPosition : rayResult.radianceOcclusion.rgb;
			reservoir.sampleInfo = hit ? rayResult.hitInfo : DEFERRED_VRT_SAMPLE_SKY;
			reservoir.packedRadiance = PackRadianceHalf3(radiance);
		}
		reservoir.M += 1.0f;
	}

	Reservoirs[pixelIndex] = reservoir;
}
