#pragma once
#include "vegetationCommon.hlsl"

uint BucketRangeIndex;
StructuredBuffer<VegetationInfo> GeometryBuffer : register(t0);
StructuredBuffer<VisibleVegetation> RedirectBuffer : register(t1);
StructuredBuffer<VegetationBucketRange> VegetationBucketRanges : register(t2);

float3 MeshScale;
float4 MeshRotation;
float3 MeshPosition;

float3 VegetationRotateMesh(float3 v)
{
	return v + 2 * cross(MeshRotation.xyz, cross(MeshRotation.xyz, v) + MeshRotation.w * v);
}

float3 VegetationMeshPosition(float3 position, VegetationInfo info, float2 yaw)
{
	float3 local = VegetationRotateMesh(position * MeshScale) + MeshPosition;
	return VegetationRotate(local * info.scale, yaw) + info.position;
}

float3 VegetationMeshNormal(float3 normal, float2 yaw)
{
	return normalize(VegetationRotate(VegetationRotateMesh(normal / MeshScale), yaw));
}

VisibleVegetation GetVisibleVegetation(uint instanceId)
{
	return RedirectBuffer[VegetationBucketRanges[BucketRangeIndex].offset + instanceId];
}

float3 VegetationColorVariation(float random)
{
	float3 p = frac(random.xxx * 0.1031);
	p += dot(p, p.yzx + 33.33);
	float weight = frac((p.x + p.y) * p.z);
	return lerp(float3(1, 0.5, 0.5), float3(1, 1, 0.85), weight);
}

void VegetationDither(float2 pixel, uint seed, uint packedFade)
{
	uint2 p = uint2(floor(pixel));
	uint hash = VegetationHash(p.x ^ VegetationHash(p.y) ^ seed);
	float coverage = float(packedFade & 0xffff) / 65535.0;
	if (VegetationRandom(hash ^ 0x1234567) >= coverage)
		discard;

	float transition = float((packedFade >> 16) & 0x7fff) / 32767.0;
	bool impostor = (packedFade & 0x80000000) != 0;
	bool selectImpostor = VegetationRandom(hash ^ 0x7654321) < transition;
	if (selectImpostor != impostor)
		discard;
}
