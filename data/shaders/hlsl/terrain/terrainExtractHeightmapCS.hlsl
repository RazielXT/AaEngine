cbuffer ExtractParams : register(b0)
{
	float2 worldMin;
	float2 worldSize;
	float2 gridWorldMin;
	float inverseChunkSize;
	uint ResIdOutput;
	uint2 dimensions;
	int2 gridMinChunk;
	uint4 heightmaps[7];
};

SamplerState LinearSampler : register(s0);

[numthreads(8, 8, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= dimensions))
		return;

	const float2 world = worldMin + (float2(id.xy) + 0.5f) / dimensions * worldSize;
	const float2 gridPosition = (world - gridWorldMin) * inverseChunkSize;
	const float padding = 32.0f / 960.0f;
	float height = 1.0f;

	if (all(gridPosition >= -padding) && all(gridPosition <= 5.0f + padding))
	{
		const int2 chunk = clamp(int2(floor(gridPosition)), 0, 4);
		const int2 worldChunk = gridMinChunk + chunk;
		const int2 slot = (worldChunk % 5 + 5) % 5;
		const uint index = slot.y * 5 + slot.x;
		const uint textureId = heightmaps[index / 4][index % 4];
		if (textureId != 0xffffffff)
		{
			const float2 uv = (32.0f + (gridPosition - chunk) * 960.0f) / 1024.0f;
			Texture2D<float> terrain = ResourceDescriptorHeap[NonUniformResourceIndex(textureId)];
			height = terrain.SampleLevel(LinearSampler, uv, 0);
		}
	}

	RWTexture2D<float> output = ResourceDescriptorHeap[ResIdOutput];
	output[id.xy] = height;
}
