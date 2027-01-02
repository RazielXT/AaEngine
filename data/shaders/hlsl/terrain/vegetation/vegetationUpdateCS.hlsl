#include "vegetationCommon.hlsl"

cbuffer CullParams : register(b0)
{
	float4 FrustumPlanes[6];
	float3 CameraPosition;
	float ChunkSize;
	float BoundsPadding;
	float MaxDistance;
	uint TypeCount;
	uint ViewMode;
	float3 VoxelCenter;
	float VoxelExtent;
};

StructuredBuffer<VegetationInfo> infoBuffer : register(t0);
StructuredBuffer<SubgroupMeta> subgroupMetaBuffer : register(t1);
StructuredBuffer<VegetationType> typeBuffer : register(t2);
RWStructuredBuffer<VegetationBucketRange> ranges : register(u0);
#ifdef SCATTER_PASS
RWStructuredBuffer<VisibleVegetation> visibleBuffer : register(u1);
#endif

groupshared bool g_visible;

bool VisibleBounds(float3 center, float3 extents)
{
	[unroll]
	for (uint i = 0; i < 6; ++i)
		if (dot(FrustumPlanes[i].xyz, center) + FrustumPlanes[i].w
			< -dot(abs(FrustumPlanes[i].xyz), extents))
			return false;
	return true;
}

bool RelevantVoxelBounds(float3 center, float3 extents)
{
	return all(abs(center - VoxelCenter) <= extents + VoxelExtent) || VisibleBounds(center, extents);
}

void Classify(VegetationInfo info, out uint mesh, out uint impostor, out float coverage, out float transition)
{
	mesh = impostor = InvalidVegetationBucket;
	coverage = transition = 0;
	if (info.typeId >= TypeCount)
		return;
	VegetationType type = typeBuffer[info.typeId];
	if (ViewMode == 1)
	{
		float2 yaw;
		sincos(info.rotation, yaw.x, yaw.y);
		float3 center = info.position + VegetationRotate(type.boundsCenter * info.scale, yaw);
		if (RelevantVoxelBounds(center, (type.boundsRadius * info.scale).xxx))
		{
			mesh = type.voxelizationBucket;
			coverage = 1;
		}
		return;
	}
	float distSq = dot(info.position - CameraPosition, info.position - CameraPosition);
	if (distSq >= type.fadeEnd * type.fadeEnd)
		return;

	float2 yaw;
	sincos(info.rotation, yaw.x, yaw.y);
	float3 center = info.position + VegetationRotate(type.boundsCenter * info.scale, yaw);
	if (!VisibleBounds(center, (type.boundsRadius * info.scale).xxx))
		return;

	float dist = sqrt(distSq);
	coverage = 1 - saturate((dist - type.fadeStart) / (type.fadeEnd - type.fadeStart));
	if (type.meshLodCount == 0 || (ViewMode == 2 && type.impostorBucket != InvalidVegetationBucket))
	{
		impostor = type.impostorBucket;
		transition = 1;
		return;
	}

	uint lod = 0;
	for (uint i = 1; i < type.meshLodCount; ++i)
		if (distSq >= type.meshDistances[i] * type.meshDistances[i])
			lod = i;
	mesh = type.meshBucketBase + lod;

	if (type.impostorBucket != InvalidVegetationBucket && dist >= type.transitionStart)
	{
		transition = saturate((dist - type.transitionStart) / (type.transitionEnd - type.transitionStart));
		if (transition > 0)
			impostor = type.impostorBucket;
		if (transition >= 1)
			mesh = InvalidVegetationBucket;
	}
}

// All lanes participate; a mixed-species wave reserves once for each bucket it contains.
void Emit(uint bucket, uint instanceIndex, uint fade)
{
	bool pending = bucket != InvalidVegetationBucket;
	while (WaveActiveAnyTrue(pending))
	{
		uint key = WaveActiveMin(pending ? bucket : InvalidVegetationBucket);
		bool matching = pending && bucket == key;
		uint count = WaveActiveCountBits(matching);
		uint base = 0;
		if (WaveIsFirstLane())
		{
#ifdef SCATTER_PASS
			InterlockedAdd(ranges[key].cursor, count, base);
#else
			InterlockedAdd(ranges[key].count, count, base);
#endif
		}
		base = WaveReadLaneFirst(base);
		uint offset = WavePrefixCountBits(matching);
#ifdef SCATTER_PASS
		if (matching)
		{
			VisibleVegetation record;
			record.instanceIndex = instanceIndex;
			record.fade = fade;
			visibleBuffer[ranges[key].offset + base + offset] = record;
		}
#endif
		pending = pending && !matching;
	}
}

[numthreads(64, 1, 1)]
void main(uint3 groupID : SV_GroupID, uint groupIndex : SV_GroupIndex)
{
	uint subgroup = groupID.x;
	SubgroupMeta meta = subgroupMetaBuffer[subgroup];
	uint count = min(uint(max(meta.counter, 0)), MaxItemsPerSubgroup);
	if (groupIndex == 0)
	{
		g_visible = false;
		if (count != 0)
		{
			float size = ChunkSize / SubgroupsPerDim;
			float3 center = float3(meta.worldMinX + size * 0.5,
				float(meta.minY + meta.maxY) * 0.005, meta.worldMinZ + size * 0.5);
			float3 extents = float3(size * 0.5, float(meta.maxY - meta.minY) * 0.005, size * 0.5) + BoundsPadding + 0.01;
			float3 nearest = max(abs(center - CameraPosition) - extents, 0);
			g_visible = ViewMode == 1 ? RelevantVoxelBounds(center, extents)
				: dot(nearest, nearest) < MaxDistance * MaxDistance && VisibleBounds(center, extents);
		}
	}
	GroupMemoryBarrierWithGroupSync();
	if (!g_visible)
		return;

	for (uint block = 0; block < count; block += 64)
	{
		uint i = block + groupIndex;
		uint mesh = InvalidVegetationBucket, impostor = InvalidVegetationBucket;
		float coverage = 0, transition = 0;
		uint index = subgroup * MaxItemsPerSubgroup + i;
		if (i < count)
			Classify(infoBuffer[index], mesh, impostor, coverage, transition);
		float impostorCoverage = coverage;
		if (ViewMode >= 2 && impostor != InvalidVegetationBucket)
		{
			VegetationInfo info = infoBuffer[index];
			VegetationType type = typeBuffer[info.typeId];
			if (type.castsImpostorShadows == 0)
				impostor = InvalidVegetationBucket;
			else if (type.shadowEnd > type.shadowStart)
			{
				float offset = (VegetationRandom(info.seed ^ 0x3c6ef372) * 2 - 1) * type.shadowVariation;
				float distance = length(info.position - CameraPosition);
				impostorCoverage *= 1 - smoothstep(type.shadowStart + offset, type.shadowEnd + offset, distance);
				if (impostorCoverage <= 0)
					impostor = InvalidVegetationBucket;
			}
		}
		Emit(mesh, index, PackVegetationFade(coverage, transition, false));
		Emit(impostor, index, PackVegetationFade(impostorCoverage, transition, true));
	}
}
