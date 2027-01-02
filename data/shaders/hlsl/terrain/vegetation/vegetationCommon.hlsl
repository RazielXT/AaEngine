#pragma once

struct VegetationInfo
{
	float3 position;
	float rotation;
	float scale;
	float random;
	uint typeId;
	uint seed;
};

struct VegetationType
{
	float3 boundsCenter;
	float boundsRadius;
	uint meshBucketBase;
	uint meshLodCount;
	uint impostorBucket;
	uint layerIndex;
	float4 meshDistances;
	float transitionStart;
	float transitionEnd;
	float fadeStart;
	float fadeEnd;
	float minScale;
	float maxScale;
	uint voxelizationBucket;
	uint padding;
	float shadowStart;
	float shadowEnd;
	float shadowVariation;
	uint castsImpostorShadows;
};

struct SubgroupMeta
{
	int counter;
	int minY;
	int maxY;
	int _pad;
	float worldMinX;
	float worldMinZ;
	float _pad1;
	float _pad2;
};

struct VegetationBucketRange
{
	uint offset;
	uint count;
	uint cursor;
	uint padding;
};

struct VisibleVegetation
{
	uint instanceIndex;
	uint fade;
};

static const uint SubgroupsPerDim = 8;
static const uint SubgroupCount = SubgroupsPerDim * SubgroupsPerDim;
static const uint MaxItemsPerSubgroup = 1024;
static const uint InvalidVegetationBucket = 0xffffffff;

float3 VegetationRotate(float3 v, float2 yawSinCos)
{
	return float3(yawSinCos.y * v.x + yawSinCos.x * v.z, v.y,
		yawSinCos.y * v.z - yawSinCos.x * v.x);
}

uint VegetationHash(uint value)
{
	value ^= value >> 16;
	value *= 0x7feb352d;
	value ^= value >> 15;
	value *= 0x846ca68b;
	return value ^ (value >> 16);
}

float VegetationRandom(uint seed)
{
	return float(VegetationHash(seed) >> 8) * (1.0 / 16777216.0);
}

uint PackVegetationFade(float coverage, float transition, bool impostor)
{
	return uint(round(saturate(coverage) * 65535.0))
		| (uint(round(saturate(transition) * 32767.0)) << 16)
		| (impostor ? 0x80000000 : 0);
}
