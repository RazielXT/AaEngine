#pragma once

#include "deferredVRT_computeCommon.hlsl"
#include "hlsl/sky/SkyColor.hlsl"

// ReSTIR GI reservoir, one per half-res pixel.
// The sample y is a voxel hit point (with face + cascade, so radiance can be re-read from the voxels)
// or a sky direction. Target function p^(y) = luminance(L(y)) * cos(theta), source pdf = cos(theta) / PI.
// Estimate of the (cosine-weighted, /PI) incoming radiance: L(y) * cos(theta) / PI * W.
#define DEFERRED_VRT_RESERVOIR_EMPTY 0xFFFFFFFFu
#define DEFERRED_VRT_SAMPLE_SKY 0x20u

static const float DeferredVrtPi = 3.14159265f;

struct DeferredVrtReservoir
{
	float3 samplePos;     // hit point, or sky direction when DEFERRED_VRT_SAMPLE_SKY is set
	uint sampleInfo;      // cascade (bits 0-1) | face (bits 2-4) | sky flag, or DEFERRED_VRT_RESERVOIR_EMPTY
	uint2 packedRadiance; // L(y) as half3, plus half p^ at the pixel W was normalized for (high bits of .y)
	float W;              // unbiased contribution weight; holds the weight sum while candidates are streamed in
	float M;              // number of candidates represented
};

DeferredVrtReservoir DeferredVrtEmptyReservoir()
{
	DeferredVrtReservoir r;
	r.samplePos = 0;
	r.sampleInfo = DEFERRED_VRT_RESERVOIR_EMPTY;
	r.packedRadiance = 0;
	r.W = 0;
	r.M = 0;
	return r;
}

uint2 PackRadianceHalf3(float3 L)
{
	uint3 h = f32tof16(L);
	return uint2(h.x | (h.y << 16), h.z);
}

// Radiance entering reservoirs: finite, non-negative and inside half range (packing above 65504 gives inf)
float3 SanitizeRadiance(float3 L)
{
	return all(isfinite(L)) ? clamp(L, 0.0f, 60000.0f) : 0.0f;
}

// Below this p^ a sample contributes nothing visible; dividing by it (especially when the GPU flushes
// M * p^ to zero as a denormal) produces inf W, and inf * 0 radiance channels become NaN
static const float RestirMinTarget = 1e-6f;

float RestirFinalizeW(float weightSum, float M, float target)
{
	if (target < RestirMinTarget || M <= 0.0f)
		return 0.0f;

	float W = weightSum / (M * target);
	return isfinite(W) ? W : 0.0f;
}

float3 UnpackRadianceHalf3(uint2 p)
{
	return f16tof32(uint3(p.x & 0xffffu, p.x >> 16, p.y & 0xffffu));
}

// Radiance plus the target p^ the reservoir's W was normalized against (W = wsum / (M * p^))
uint2 PackRadianceAndSourceTarget(float3 L, float sourceTarget)
{
	uint2 p = PackRadianceHalf3(L);
	p.y |= f32tof16(sourceTarget) << 16;
	return p;
}

float UnpackSourceTarget(uint2 p)
{
	return f16tof32(p.y >> 16);
}

// Reusing a sample at another pixel scales its weight by p^_here / p^_source. A sample that was
// near-grazing at its source (tiny p^_source, huge W) can explode when reused where it faces
// directly, producing bright pops that linger in history. Capping the ratio bounds a reused
// contribution to a few times the source reservoir's own weight sum.
static const float RestirMaxTargetRatio = 4.0f;

float RestirReuseTarget(float targetHere, float sourceTarget)
{
	return min(targetHere, RestirMaxTargetRatio * sourceTarget);
}

float RestirLuminance(float3 L)
{
	return dot(L, float3(0.2126f, 0.7152f, 0.0722f));
}

uint PcgHash(uint v)
{
	uint state = v * 747796405u + 2891336453u;
	uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
	return (word >> 22u) ^ word;
}

float RestirRandom(uint2 pixel, uint frame, uint salt)
{
	uint h = PcgHash(pixel.x ^ PcgHash(pixel.y ^ PcgHash(frame ^ PcgHash(salt))));
	return float(h >> 8) * (1.0f / 16777216.0f);
}

// Weighted reservoir sampling step; returns true when the candidate replaces the current sample
bool RestirStream(inout DeferredVrtReservoir r, float weight, float random)
{
	r.W += weight;
	return weight > 0.0f && random * r.W < weight;
}

float3 DeferredVrtSkyRadiance(float3 dir, SkyParams sky, SamplerState linearSampler)
{
	float3 skyColor = getSkyColor(dir, sky, linearSampler);
	skyColor *= step(0, sky.SunDirection.y);

	float t = saturate(dir.y * 0.75 + 0.25);
	float3 ambientColor = getSkyColor(sky.SunDirection, sky, linearSampler) * 0.5f + float3(0.1, 0.15, 0.2) * saturate(sky.SunDirection.y);
	return lerp(ambientColor, skyColor, 1 - t * 0.9f);
}

float3 DeferredVrtSampleDirection(DeferredVrtReservoir r, float3 origin)
{
	if (r.sampleInfo & DEFERRED_VRT_SAMPLE_SKY)
		return r.samplePos;

	float3 toSample = r.samplePos - origin;
	float len2 = dot(toSample, toSample);
	return len2 > 1e-12f ? toSample * rsqrt(len2) : float3(0, 0, 0); // zero direction gives p^ = 0
}

float DeferredVrtTarget(float3 L, float3 dir, float3 normal, out float cosTheta)
{
	cosTheta = dot(normal, dir);
	return cosTheta > 0.0f ? RestirLuminance(L) * cosTheta : 0.0f;
}

// Re-reads the current radiance of a stored sample, as seen from 'dir'. Voxel samples are looked up
// in the cascade they were hit in; if it scrolled away from the point, the stored radiance is kept.
float3 DeferredVrtRefreshRadiance(DeferredVrtReservoir r, float3 dir, AnisoSeparateSceneVoxelCbufferIndexed voxelInfo, SkyParams sky, SamplerState linearSampler)
{
	if (r.sampleInfo & DEFERRED_VRT_SAMPLE_SKY)
		return SanitizeRadiance(DeferredVrtSkyRadiance(dir, sky, linearSampler));

	uint face = (r.sampleInfo >> 2) & 7u;
	float3 faceNormal = DeferredVrtFaceNormal(face);

	// The stored face must still face the shading point
	if (dot(dir, faceNormal) >= 0.0f)
		return 0;

	AnisoSeparateSceneVoxelChunkInfo cascade = voxelInfo.Voxels[r.sampleInfo & 3u];

	// Hit point lies on the voxel face; step half a voxel inside to address the hit voxel
	float3 voxelPos = (r.samplePos - faceNormal * (0.5f / cascade.Density) - cascade.Offset) * cascade.Density;
	int3 voxelCoord = int3(floor(voxelPos));
	int voxelCount = int(cascade.WorldSize * cascade.Density + 0.5f);

	if (any(voxelCoord < 0) || any(voxelCoord >= voxelCount))
		return UnpackRadianceHalf3(r.packedRadiance);

	Texture3D<float4> faceTex = GetTexture3D(GetFaceTexId(cascade, face));
	return SanitizeRadiance(faceTex.Load(int4(voxelCoord, 0)).rgb * DEFERRED_VRT_HIT_RADIANCE_SCALE);
}
