RWTexture2D<float> OutHeightmap : register(u0);

int2 GridOffset;
uint TexIdNoise;

SamplerState LinearWrapSampler : register(s0);

[numthreads(8, 8, 1)]
void CSMain(uint3 DTid : SV_DispatchThreadID)
{
	const float GridUnitSize = 32.0f;
	const float GridStepUnits = 30;
	//const float GridStepSize = GridStepUnits * GridUnitSize;

	int2 GridUnitsOffset = (GridOffset * GridStepUnits) - 1;
	float2 gridOffsetUv = GridUnitsOffset / GridUnitSize;

	float2 dispatchUv = DTid.xy / 1024.0f;
	float2 globalUnitPos = gridOffsetUv + dispatchUv;

	float2 uv = globalUnitPos;
	Texture2D<float> TerrainTexture = ResourceDescriptorHeap[TexIdNoise];
	float height = TerrainTexture.SampleLevel(LinearWrapSampler, uv, 0);
	float height2 = TerrainTexture.SampleLevel(LinearWrapSampler, (uv + 0.5f) * 0.7f, 0);

	height = (height + height2) / 1.5f;

	OutHeightmap[DTid.xy] = height;
}
