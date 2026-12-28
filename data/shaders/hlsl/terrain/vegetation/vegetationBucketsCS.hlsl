#include "vegetationCommon.hlsl"

cbuffer BucketParams : register(b0)
{
	uint BucketCount;
	uint CommandCount;
};

RWStructuredBuffer<VegetationBucketRange> ranges : register(u0);
#ifndef CLEAR_PASS
StructuredBuffer<uint2> commandInfo : register(t0);
RWByteAddressBuffer commands : register(u1);
#endif

#ifdef CLEAR_PASS
[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x < BucketCount)
		ranges[id.x] = (VegetationBucketRange)0;
}
#else
// The table is small (one bucket per type/representation), not one entry per instance.
[numthreads(1, 1, 1)]
void main()
{
	uint offset = 0;
	for (uint i = 0; i < BucketCount; ++i)
	{
		ranges[i].offset = offset;
		ranges[i].cursor = 0;
		offset += ranges[i].count;
	}
	for (uint j = 0; j < CommandCount; ++j)
	{
		uint2 info = commandInfo[j];
		commands.Store(j * 20 + 4, ranges[info.x].count);
	}
}
#endif
