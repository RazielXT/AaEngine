#include "deferredVRT_restirCommon.hlsl"
#include "deferredVRT_denoiseCommon.hlsl"

cbuffer CB0 : register(b0)
{
	float4x4 InvViewProjectionMatrix;
	uint2 ViewportSize;
	uint TexIdNormal;
	uint TexIdDepth;
	uint ResIdOutput;
	uint RayCount;
	uint FrameCounter;
	uint Padding0;
};

// Temporal reservoirs (finalized W). Read only; the spatial result is not fed back into
// next frame's temporal reuse, which would compound spatial correlation over time.
RWStructuredBuffer<DeferredVrtReservoir> Reservoirs : register(u0);
RWStructuredBuffer<DeferredVrtAccumulatedResult> AccumulatedResults : register(u1);

// Neighbours per pixel and their max distance in half-res pixels. Larger radius / more samples
// find rare bright samples more often but makes residual noise blotchier (correlated over the radius).
#if VRT_RESTIR_SPATIAL
static const uint SpatialSampleCount = 5;
#else
static const uint SpatialSampleCount = 0;
#endif
static const float SpatialRadius = 10.0f;

// Neighbour must lie on a similar surface
static const float SpatialDepthThreshold = 0.1f;   // relative depth difference
static const float SpatialNormalThreshold = 0.9f;  // normal dot

// Reconnection Jacobians outside [1/JacobianMax, JacobianMax] are rejected to avoid fireflies
static const float JacobianMax = 10.0f;

// Jacobian of moving the reconnection from neighbour origin to this pixel's origin, for a
// sample on a voxel face: (cos at sample toward here / cos toward neighbour) * (dist_neighbour^2 / dist_here^2)
float ReconnectionJacobian(DeferredVrtReservoir s, float3 origin, float3 neighbourOrigin)
{
	if (s.sampleInfo & DEFERRED_VRT_SAMPLE_SKY)
		return 1.0f; // infinitely distant, solid angle unchanged

	float3 faceNormal = DeferredVrtFaceNormal((s.sampleInfo >> 2) & 7u);

	float3 toHere = origin - s.samplePos;
	float3 toNeighbour = neighbourOrigin - s.samplePos;
	float distHere2 = dot(toHere, toHere);
	float distNeighbour2 = dot(toNeighbour, toNeighbour);

	float cosHere = dot(faceNormal, toHere) * rsqrt(max(distHere2, 1e-8f));
	float cosNeighbour = dot(faceNormal, toNeighbour) * rsqrt(max(distNeighbour2, 1e-8f));

	if (cosHere <= 0.0f || cosNeighbour <= 0.0f)
		return 0.0f;

	float jacobian = (cosHere / cosNeighbour) * (distNeighbour2 / max(distHere2, 1e-8f));
	return (jacobian > JacobianMax || jacobian < 1.0f / JacobianMax) ? 0.0f : jacobian;
}

[numthreads(8, 8, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
	uint2 pixel = DTid.xy;
	if (any(pixel >= ViewportSize))
		return;

	float3 normal = LoadDeferredVrtNormal(pixel, ViewportSize, TexIdNormal);
	if (all(normal == float3(0, 0, 0)))
		return; // temporal pass already wrote the background output

	uint pixelIndex = PixelIndex(pixel, ViewportSize);
	float depth = LoadDeferredVrtDepth(pixel, ViewportSize, TexIdDepth);
	float3 origin = ReconstructDeferredVrtWorldPosition(pixel, ViewportSize, depth, InvViewProjectionMatrix) + normal;

	// Start from this pixel's temporal reservoir
	DeferredVrtReservoir center = Reservoirs[pixelIndex];
	DeferredVrtReservoir reservoir = center;
	reservoir.W = 0;
	reservoir.M = center.M;

	float3 selectedRadiance = UnpackRadianceHalf3(center.packedRadiance);
	float selectedCos = 0;
	float selectedTarget = 0;
	if (center.sampleInfo != DEFERRED_VRT_RESERVOIR_EMPTY)
	{
		selectedTarget = DeferredVrtTarget(selectedRadiance, DeferredVrtSampleDirection(center, origin), normal, selectedCos);
		reservoir.W = selectedTarget * center.W * center.M;
	}

	// Golden-angle spiral with a random per-pixel rotation and radius jitter
	float rotation = RestirRandom(pixel, FrameCounter, 0x5a7au) * 2.0f * DeferredVrtPi;
	float radiusJitter = RestirRandom(pixel, FrameCounter, 0x1d3fu);

	[loop]
	for (uint i = 0; i < SpatialSampleCount; i++)
	{
		float radius = SpatialRadius * sqrt((i + radiusJitter) / SpatialSampleCount);
		float angle = rotation + i * 2.39996323f;
		int2 neighbourPixel = int2(pixel) + int2(round(float2(cos(angle), sin(angle)) * max(radius, 1.0f)));

		if (any(neighbourPixel < 0) || any(neighbourPixel >= int2(ViewportSize)) || all(neighbourPixel == int2(pixel)))
			continue;

		float3 neighbourNormal = LoadDeferredVrtNormal(uint2(neighbourPixel), ViewportSize, TexIdNormal);
		float neighbourDepth = LoadDeferredVrtDepth(uint2(neighbourPixel), ViewportSize, TexIdDepth);

		if (dot(normal, neighbourNormal) < SpatialNormalThreshold)
			continue;
		if (abs(depth - neighbourDepth) / max(depth, 1e-5f) > SpatialDepthThreshold)
			continue;

		DeferredVrtReservoir neighbour = Reservoirs[PixelIndex(uint2(neighbourPixel), ViewportSize)];

		// A matching neighbour that found nothing (all black candidates) still counts: skipping it
		// would drop that evidence of darkness and bias the result brighter, mostly in low light
		reservoir.M += neighbour.M;

		if (neighbour.sampleInfo == DEFERRED_VRT_RESERVOIR_EMPTY || neighbour.W <= 0.0f)
			continue;

		float3 neighbourOrigin = ReconstructDeferredVrtWorldPosition(uint2(neighbourPixel), ViewportSize, neighbourDepth, InvViewProjectionMatrix) + neighbourNormal;
		float jacobian = ReconnectionJacobian(neighbour, origin, neighbourOrigin);

		// Radiance stored by the temporal pass is per voxel face, valid from any front-facing direction
		// (ReconnectionJacobian returns 0 for back-facing). No visibility test between this pixel and the sample yet.
		float3 neighbourRadiance = UnpackRadianceHalf3(neighbour.packedRadiance);
		float neighbourCos;
		float neighbourTarget = DeferredVrtTarget(neighbourRadiance, DeferredVrtSampleDirection(neighbour, origin), normal, neighbourCos);

		float reuseTarget = RestirReuseTarget(neighbourTarget * jacobian, UnpackSourceTarget(neighbour.packedRadiance));
		if (RestirStream(reservoir, reuseTarget * neighbour.W * neighbour.M, RestirRandom(pixel, FrameCounter, 0x3c00u + i)))
		{
			reservoir.samplePos = neighbour.samplePos;
			reservoir.sampleInfo = neighbour.sampleInfo;
			selectedRadiance = neighbourRadiance;
			selectedCos = neighbourCos;
			selectedTarget = neighbourTarget;
		}
	}

	float W = selectedTarget > 0.0f ? reservoir.W / (reservoir.M * selectedTarget) : 0.0f;
	float3 radiance = selectedRadiance * (selectedCos / DeferredVrtPi) * W;

	float4 average = AccumulatedResults[pixelIndex].radianceOcclusion / float(max(1u, RayCount));

	// No sample found anywhere (or VRT_RESTIR disabled, reservoirs are empty): plain average
	if (reservoir.sampleInfo == DEFERRED_VRT_RESERVOIR_EMPTY)
		radiance = average.rgb;

	RWTexture2D<float4> Output = ResourceDescriptorHeap[ResIdOutput];
	Output[pixel] = float4(radiance, average.a);
}
