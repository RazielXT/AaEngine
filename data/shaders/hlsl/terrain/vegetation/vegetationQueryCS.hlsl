#include "vegetationCommon.hlsl"

cbuffer QueryParams : register(b0)
{
	float2 QueryCenter;
	float QueryRadius;
	float ChunkSize;
	uint Capacity;
	uint TypeCount;
};

StructuredBuffer<VegetationInfo> instances : register(t0);
StructuredBuffer<SubgroupMeta> subgroups : register(t1);
StructuredBuffer<uint> enabledTypes : register(t2);
RWStructuredBuffer<uint4> output : register(u0);

groupshared bool relevant;

[numthreads(64, 1, 1)]
void main(uint3 group : SV_GroupID, uint lane : SV_GroupIndex)
{
	SubgroupMeta meta = subgroups[group.x];
	uint count = min(uint(max(meta.counter, 0)), MaxItemsPerSubgroup);
	if (lane == 0)
	{
		float size = ChunkSize / SubgroupsPerDim;
		float2 nearest = max(max(float2(meta.worldMinX, meta.worldMinZ) - QueryCenter,
			QueryCenter - (float2(meta.worldMinX, meta.worldMinZ) + size)), 0);
		relevant = count != 0 && dot(nearest, nearest) <= QueryRadius * QueryRadius;
	}
	GroupMemoryBarrierWithGroupSync();
	if (!relevant)
		return;
	for (uint block = 0; block < count; block += 64)
	{
		uint index = block + lane;
		if (index >= count)
			continue;
		VegetationInfo item = instances[group.x * MaxItemsPerSubgroup + index];
		if (item.typeId >= TypeCount || enabledTypes[item.typeId] == 0)
			continue;
		float2 delta = item.position.xz - QueryCenter;
		if (dot(delta, delta) > QueryRadius * QueryRadius)
			continue;
		uint destination;
		InterlockedAdd(output[0].x, 1, destination);
		if (destination < Capacity)
		{
			output[1 + destination * 2] = uint4(asuint(item.position), asuint(item.rotation));
			output[2 + destination * 2] = uint4(asuint(item.scale), item.typeId, item.seed, 0);
		}
	}
}
