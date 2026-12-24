uint width, height;
uint ResIdWaterMap;
uint ResIdVelocityMap;
float2 TexelWorldSize;
float HeightScale;

RWTexture2D<float2> WaterNormal : register(u0);
RWTexture2D<float> WaterHeight : register(u1);
RWTexture2D<half2> WaterFlow : register(u2);

groupshared float Heights[12][12];

float readSmoothedHeight(int2 p)
{
	float value = Heights[p.y][p.x];
	[unroll]
	for (int y = -1; y <= 1; y++)
	{
		[unroll]
		for (int x = -1; x <= 1; x++)
			value += Heights[p.y + y][p.x + x];
	}
	return value / 10.0f;
}

[numthreads(8, 8, 1)]
void CSMain(uint3 DTid : SV_DispatchThreadID, uint3 GTid : SV_GroupThreadID,
	uint3 GId : SV_GroupID, uint groupIndex : SV_GroupIndex)
{
	Texture2D<float> Heightmap = ResourceDescriptorHeap[ResIdWaterMap];
	// Two texels of halo cover smoothing plus central differences.
	for (uint i = groupIndex; i < 144; i += 64)
	{
		int2 local = int2(i % 12, i / 12);
		int2 source = clamp(int2(GId.xy * 8) + local - 2, int2(0, 0), int2(width, height) - 1);
		Heights[local.y][local.x] = Heightmap.Load(int3(source, 0));
	}
	GroupMemoryBarrierWithGroupSync();

	if (DTid.x >= width || DTid.y >= height)
		return;

	int2 p = int2(GTid.xy) + 2;
	float heightValue = readSmoothedHeight(p);
	float2 gradient = float2(
		readSmoothedHeight(p + int2(1, 0)) - readSmoothedHeight(p - int2(1, 0)),
		readSmoothedHeight(p + int2(0, 1)) - readSmoothedHeight(p - int2(0, 1)));
	gradient *= HeightScale / (2.0f * TexelWorldSize);
	float3 normal = normalize(float3(-gradient.x, 1, -gradient.y));

	WaterNormal[DTid.xy] = normal.xz;
	WaterHeight[DTid.xy] = heightValue;

	Texture2D<float2> VelocityMap = ResourceDescriptorHeap[ResIdVelocityMap];
	float2 velocity = VelocityMap.Load(int3(DTid.xy, 0));
	// Simulation velocities use the solver's 0.1-unit cell spacing.
	WaterFlow[DTid.xy] = (half2)(velocity * TexelWorldSize / 0.1f);
}
