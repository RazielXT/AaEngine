#include "hlsl/common/ResourceAccess.hlsl"
#include "hlsl/grid/heightmapGridSampling.hlsl"
#include "vegetationCommon.hlsl"

cbuffer PlacementParams : register(b0)
{
	uint TexIdTerrainDepth;
	float TerrainHeight;
	float2 TerrainOffset;
	float2 ChunkWorldSize;
	float2 SubUvOffset;
	float2 SubUvScale;
	uint TexIdNoise;
	uint SubgroupBase;
	uint TypeBase;
	uint TypeCount;
	uint LayerSeed;
	float TerrainWorldSize;
};

StructuredBuffer<VegetationType> typeBuffer : register(t0);
RWStructuredBuffer<VegetationInfo> infoBuffer : register(u0);
RWStructuredBuffer<SubgroupMeta> subgroupMetaBuffer : register(u1);
SamplerState LinearWrapSampler : register(s0);

uint getVegetationInfo(out VegetationInfo info, float2 coords, uint seed)
{
	// Map local coords [0,1] to the sub-region of the terrain heightmap
	float2 heightmapUv = SubUvOffset + coords * SubUvScale;
	float2 texCoords = RemapGridTextureUV(heightmapUv);

	Texture2D<float> heightmap = GetTexture2D1f(TexIdTerrainDepth);
	float height = heightmap.SampleLevel(LinearWrapSampler, texCoords, 0);
	uint width, heightPixels;
	heightmap.GetDimensions(width, heightPixels);
	float2 texel = 1.0 / float2(width, heightPixels);
	float heightRight = heightmap.SampleLevel(LinearWrapSampler, texCoords + float2(texel.x, 0), 0);
	float heightUp = heightmap.SampleLevel(LinearWrapSampler, texCoords + float2(0, texel.y), 0);
	float3 normal = normalize(float3(-(heightRight - height) * TerrainHeight / (TerrainWorldSize / (width - 1)),
		1, -(heightUp - height) * TerrainHeight / (TerrainWorldSize / (heightPixels - 1))));

	// Position: coords [0,1] map to one vegetation chunk
	info.position.xz = (coords - 0.5f) * ChunkWorldSize;
	info.position.y = (height - 0.5f) * TerrainHeight;
	info.position.xz += TerrainOffset;

	info.seed = seed;
	info.typeId = TypeBase + VegetationHash(seed) % TypeCount;
	info.random = VegetationRandom(seed ^ 0x92d68ca2);
	info.rotation = VegetationRandom(seed ^ 0xa511e9b3) * 6.28318530718;
	VegetationType type = typeBuffer[info.typeId];
	info.scale = lerp(type.minScale, type.maxScale, info.random);

	Texture2D<float> noisemap = GetTexture2D1f(TexIdNoise);
	float noise = noisemap.SampleLevel(LinearWrapSampler, info.position.xz * 0.002, 0);

	if (noise < 0.435f)
		return 0;

	return normal.y > 0.982f ? 1 : 0;
}

[numthreads(8, 8, 1)]
void main(uint3 dispatchThreadID : SV_DispatchThreadID)
{
	VegetationInfo info;
	const uint ItemsPerThread = 8;
	const float ItemsTotalWidth = 4 * 8 * ItemsPerThread;

	// Each subgroup covers 32 positions per dim, each thread covers 8 items, so 4 threads per subgroup dim
	uint2 subgroupIdx = dispatchThreadID.xy / 4;
	uint subgroupLinear = SubgroupBase + subgroupIdx.y * SubgroupsPerDim + subgroupIdx.x;

	// Store this subgroup's world-space min (X,Z) so culling can build its bbox without a per-chunk buffer.
	float subgroupSize = ChunkWorldSize.x / SubgroupsPerDim;
	float2 chunkWorldMin = TerrainOffset - ChunkWorldSize * 0.5;
	if (all(dispatchThreadID.xy % 4 == 0))
	{
		subgroupMetaBuffer[subgroupLinear].worldMinX = chunkWorldMin.x + subgroupIdx.x * subgroupSize;
		subgroupMetaBuffer[subgroupLinear].worldMinZ = chunkWorldMin.y + subgroupIdx.y * subgroupSize;
	}

	for (uint x = 0; x < ItemsPerThread; x++)
		for (uint y = 0; y < ItemsPerThread; y++)
		{
			uint2 localCandidate = dispatchThreadID.xy * ItemsPerThread + uint2(x, y);
			int2 worldCandidate = int2(round(chunkWorldMin * ItemsTotalWidth / ChunkWorldSize)) + int2(localCandidate);
			uint seed = VegetationHash(asuint(worldCandidate.x) ^ VegetationHash(asuint(worldCandidate.y)) ^ LayerSeed);
			float2 coords = (float2(localCandidate) + float2(VegetationRandom(seed), VegetationRandom(seed ^ 0x68bc21eb))) / ItemsTotalWidth;

			if (getVegetationInfo(info, coords, seed) != 0)
			{
				int index;
				InterlockedAdd(subgroupMetaBuffer[subgroupLinear].counter, 1, index);

				if ((uint)index < MaxItemsPerSubgroup)
				{
					infoBuffer[subgroupLinear * MaxItemsPerSubgroup + index] = info;

					int posYInt = int(info.position.y * 100.0);
					InterlockedMin(subgroupMetaBuffer[subgroupLinear].minY, posYInt);
					InterlockedMax(subgroupMetaBuffer[subgroupLinear].maxY, posYInt);
				}
			}
		}
}
