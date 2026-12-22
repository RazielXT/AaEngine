cbuffer InitializeParams : register(b0)
{
	uint2 gridSize;
	uint ResIdSourceHeight;
	uint ResIdOutputHeight;
	uint ResIdOutputVelocity;
	uint mode;
	float flatHeight;
	float maximumHeight;
};

[numthreads(8, 8, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= gridSize))
		return;

	float height = flatHeight;
	if (mode == 1)
	{
		Texture2D<float> source = ResourceDescriptorHeap[ResIdSourceHeight];
		height = source.Load(int3(id.xy, 0));
	}
	else if (mode == 2)
	{
		Texture2D<float4> source = ResourceDescriptorHeap[ResIdSourceHeight];
		uint width, heightPixels;
		source.GetDimensions(width, heightPixels);
		float2 uv = saturate((float2(id.xy) - 32.0f) / (float2(gridSize) - 64.0f));
		uint2 p = min(uint2(uv * float2(width, heightPixels)),
			uint2(width - 1, heightPixels - 1));
		height = lerp(flatHeight, maximumHeight, saturate(source.Load(int3(p, 0)).r));
	}

	RWTexture2D<float> outputHeight = ResourceDescriptorHeap[ResIdOutputHeight];
	RWTexture2D<float2> outputVelocity = ResourceDescriptorHeap[ResIdOutputVelocity];
	outputHeight[id.xy] = height;
	outputVelocity[id.xy] = 0.0f;
}
