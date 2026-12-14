#include "deferredVRT_computeCommon.hlsl"

cbuffer CB0 : register(b0)
{
	float4x4 InvViewProjectionMatrix;
	float3 CameraPosition;
	uint TexIdBlueNoise;
	uint2 ViewportSize;
	uint TexIdNormal;
	uint TexIdDepth;
	uint RayCount;
	uint OutputQueueIndex;
	uint FrameCounter;
	uint Padding0;
};

RWStructuredBuffer<DeferredVrtRayData> OutputRays : register(u0);
RWStructuredBuffer<uint> QueueState : register(u1);
RWStructuredBuffer<uint> DispatchArgs : register(u2);

// Hemisphere stratification: 4+ rays use quadrants (extra rays share quadrants with their own
// blue noise stream), 2-3 rays split azimuth in halves, 1 ray is unstratified.
float2 StratifiedSample(float2 noise, uint rayIndex)
{
	uint strata = RayCount >= 4 ? 4 : (RayCount >= 2 ? 2 : 1);
	uint stratum = rayIndex % strata;
	uint2 grid = uint2(strata >= 2 ? 2 : 1, strata >= 4 ? 2 : 1);

	float2 offset = float2(stratum % grid.x, stratum / grid.x);
	return (offset + noise) / float2(grid);
}

[numthreads(8, 8, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
	uint2 pixel = DTid.xy;
	if (any(pixel >= ViewportSize))
		return;

	float3 worldNormal = LoadDeferredVrtNormal(pixel, ViewportSize, TexIdNormal);
	float depth = LoadDeferredVrtDepth(pixel, ViewportSize, TexIdDepth);

	// Background pixels trace nothing; the collect pass detects them from the normal
	bool valid = any(worldNormal != float3(0, 0, 0));

	uint validCount = WaveActiveCountBits(valid);
	if (validCount == 0)
		return;

	uint base = 0;
	if (WaveIsFirstLane())
	{
		uint rayTotal = validCount * RayCount;
		InterlockedAdd(QueueState[OutputQueueIndex], rayTotal, base);
		InterlockedMax(DispatchArgs[0], (base + rayTotal + DEFERRED_VRT_TRACE_THREADS - 1) / DEFERRED_VRT_TRACE_THREADS);
	}
	base = WaveReadLaneFirst(base);

	if (!valid)
		return;

	uint lane = WavePrefixCountBits(valid);

	float3 up = abs(worldNormal.y) < 0.999 ? float3(0, 1, 0) : float3(1, 0, 0);
	float3 worldTangent = normalize(cross(up, worldNormal));
	float3 worldBinormal = cross(worldNormal, worldTangent);

	Texture2D<float> blueNoise = ResourceDescriptorHeap[TexIdBlueNoise];

	DeferredVrtRayData ray;
	ray.packedNormal = PackR11G10B11_SNORM(worldNormal);
	ray.depth = depth;
	ray.tCurrent = 0.0f;

	for (uint r = 0; r < RayCount; r++)
	{
		float2 noise = AnimatedBlueNoise2D(blueNoise, pixel, r, FrameCounter);
		float3 rayDirection = CosineWeightedHemisphere(StratifiedSample(noise, r), worldNormal, worldTangent, worldBinormal);

		ray.packedData = PackRay(pixel, r);
		ray.packedDirection = PackDirection(rayDirection);

		// Ray-index-major within the wave: consecutive trace threads get the same stratum
		// of neighbouring pixels, i.e. similar directions and voxel footprints
		OutputRays[base + r * validCount + lane] = ray;
	}
}
