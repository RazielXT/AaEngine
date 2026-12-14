#pragma once

#include "WorldReconstruction.hlsl"
#include "hlsl/voxels/anisoSeparate/VoxelRayTracingCommon.hlsl"
#include "hlsl/common/Random.hlsl"

#define DEFERRED_VRT_TRACE_THREADS 64

// One queued ray. All rays of all pixels are traced together; result slot = pixelIndex * RayCount + rayIndex.
struct DeferredVrtRayData
{
	uint packedData;      // pixel x (12 bits) | pixel y (12 bits) | ray index (8 bits)
	uint packedNormal;
	float depth;
	float tCurrent;
	uint packedDirection; // octahedral 16:16, decode with UnpackDirection
};

// Scale applied to voxel face radiance on hit (kept in one place so ReSTIR radiance refresh matches)
#define DEFERRED_VRT_HIT_RADIANCE_SCALE 2.0f

// Result info bits (high 16 bits of packedRadianceInfo.y): cascade (0-1) | voxel face (2-4) | hit flag
#define DEFERRED_VRT_RESULT_HIT 0x20u
#define DEFERRED_VRT_RESULT_SAMPLE_MASK 0x1Fu

struct DeferredVrtRayResult
{
	uint2 packedRadianceInfo; // hit radiance as half3 (.x, low .y) | info (high .y)
	float hitT;               // hit: distance from the ray origin to the entry point of the hit voxel
	uint packedDirection;     // ray direction, also the sky direction on miss
};

struct DeferredVrtAccumulatedResult
{
	float4 radianceOcclusion;
};

uint PackRay(uint2 pixel, uint rayIndex)
{
	return (pixel.x & 0xfffu) | ((pixel.y & 0xfffu) << 12) | (rayIndex << 24);
}

uint UnpackRayIndex(uint packedData)
{
	return packedData >> 24;
}

float2 OctWrap(float2 v)
{
	return (1.0f - abs(v.yx)) * select(v >= 0.0f, 1.0f, -1.0f);
}

uint PackDirection(float3 n)
{
	n /= abs(n.x) + abs(n.y) + abs(n.z);
	float2 e = n.z >= 0.0f ? n.xy : OctWrap(n.xy);
	uint2 q = uint2(round(saturate(e * 0.5f + 0.5f) * 65535.0f));
	return q.x | (q.y << 16);
}

float3 UnpackDirection(uint p)
{
	float2 e = float2(p & 0xffffu, p >> 16) * (2.0f / 65535.0f) - 1.0f;
	float3 n = float3(e, 1.0f - abs(e.x) - abs(e.y));
	float t = saturate(-n.z);
	n.xy += select(n.xy >= 0.0f, -t, t);
	return normalize(n);
}

// Voxel face index as used by GetFaceTexId: 0 +X, 1 -X, 2 +Y, 3 -Y, 4 +Z, 5 -Z.
// A ray travelling along +axis hits the voxel's negative face.
uint DeferredVrtHitFace(uint hitAxis, float3 rayDirection)
{
	float axisDir = hitAxis == 0 ? rayDirection.x : (hitAxis == 1 ? rayDirection.y : rayDirection.z);
	return hitAxis * 2 + (axisDir > 0.0f ? 1u : 0u);
}

float3 DeferredVrtFaceNormal(uint face)
{
	uint axis = face >> 1;
	float3 n = float3(axis == 0, axis == 1, axis == 2);
	return (face & 1) ? -n : n;
}

uint PackPixel(uint2 pixel)
{
	return (pixel.x & 0xfffu) | ((pixel.y & 0xfffu) << 12);
}

uint2 UnpackPixel(uint packedData)
{
	return uint2(packedData & 0xfffu, (packedData >> 12) & 0xfffu);
}

uint PixelIndex(uint2 pixel, uint2 viewportSize)
{
	return pixel.y * viewportSize.x + pixel.x;
}

float3 CosineWeightedHemisphere(float2 xi, float3 N, float3 T, float3 B)
{
	xi = saturate(xi); // guard sqrt(1 - xi.y) against negative inputs
	float phi = 2.0 * 3.14159265 * xi.x;
	float cosTheta = sqrt(1.0 - xi.y);
	float sinTheta = sqrt(xi.y);

	float3 localDir = float3(sinTheta * cos(phi), sinTheta * sin(phi), cosTheta);
	float3 dir = T * localDir.x + B * localDir.y + N * localDir.z;
	float len = length(dir);
	return (len > 1e-6f) ? dir / len : normalize(N);
}

float3 DeferredVrtSkyColor(float3 dir)
{
	float t = saturate(dir.y * 0.75 + 0.25);
	float3 topColor = float3(0.12, 0.19, 0.32);
	float3 bottomColor = float3(0.1, 0.15, 0.2);
	return lerp(bottomColor, topColor, 1.0 - t) * 0.3f;
}

uint2 ResolveSourcePixel(uint2 pixel, uint2 viewportSize, uint2 sourceSize)
{
	// Align with the half-res linear depth (deferredVRT_initDepth): use the TOP-LEFT full-res
	// texel (2*p) of each 2x2 block. Integer mapping stays exact for odd full-res sizes too.
	return min(pixel * 2, sourceSize - 1);
}

float LoadDeferredVrtDepth(uint2 pixel, uint2 viewportSize, uint TexIdDepth)
{
	Texture2D<float> depthMap = ResourceDescriptorHeap[TexIdDepth];
	uint width, height;
	depthMap.GetDimensions(width, height);
	return depthMap.Load(uint3(ResolveSourcePixel(pixel, viewportSize, uint2(width, height)), 0)).r;
}

float3 ReconstructDeferredVrtWorldPosition(uint2 pixel, uint2 viewportSize, float depth, float4x4 invViewProjectionMatrix)
{
	// Reconstruct from the TOP-LEFT full-res texel center (2*p+0.5) so the ray origin matches the
	// depth sampled in ResolveSourcePixel and the half-res linear depth used during upsampling.
	float2 uv = (float2(pixel) + 0.25f) / float2(viewportSize);
	return ReconstructWorldPosition(uv, depth, invViewProjectionMatrix);
}

float3 LoadDeferredVrtNormal(uint2 pixel, uint2 viewportSize, uint TexIdNormal)
{
	Texture2D<float4> normalMap = ResourceDescriptorHeap[TexIdNormal];
	uint width, height;
	normalMap.GetDimensions(width, height);
	return normalMap.Load(uint3(ResolveSourcePixel(pixel, viewportSize, uint2(width, height)), 0)).rgb;
}

DeferredVrtRayResult DeferredVrtMissResult(uint packedDirection)
{
	DeferredVrtRayResult result;
	result.packedRadianceInfo = 0;
	result.hitT = 0;
	result.packedDirection = packedDirection;
	return result;
}

DeferredVrtRayResult DeferredVrtHitResult(float3 radiance, float hitT, uint packedDirection, uint cascadeIndex, uint face)
{
	uint3 h = f32tof16(radiance * DEFERRED_VRT_HIT_RADIANCE_SCALE);
	uint info = (cascadeIndex & 3u) | (face << 2) | DEFERRED_VRT_RESULT_HIT;

	DeferredVrtRayResult result;
	result.packedRadianceInfo = uint2(h.x | (h.y << 16), h.z | (info << 16));
	result.hitT = hitT;
	result.packedDirection = packedDirection;
	return result;
}

// Appends this lane's ray to a queue with one atomic per wave (keeps neighbouring rays adjacent
// in the queue and avoids contention on the counter). Must be reached by every active lane.
void DeferredVrtAppendRay(RWStructuredBuffer<DeferredVrtRayData> queue, RWStructuredBuffer<uint> queueState, uint queueIndex,
	RWStructuredBuffer<uint> dispatchArgs, bool append, DeferredVrtRayData ray)
{
	uint waveCount = WaveActiveCountBits(append);
	if (waveCount == 0)
		return;

	uint base = 0;
	if (WaveIsFirstLane())
	{
		InterlockedAdd(queueState[queueIndex], waveCount, base);
		InterlockedMax(dispatchArgs[0], (base + waveCount + DEFERRED_VRT_TRACE_THREADS - 1) / DEFERRED_VRT_TRACE_THREADS);
	}
	base = WaveReadLaneFirst(base);

	if (append)
		queue[base + WavePrefixCountBits(append)] = ray;
}
