// Hierarchical depth pyramid for reversed Z: x = closest (max) depth, y = farthest (min) depth

cbuffer CB0 : register(b0)
{
	uint ResIdSource;  // depth SRV on first pass, previous mip UAV otherwise
	uint ResIdTarget;
	uint2 SourceSize;
	uint2 TargetSize;
	uint FirstPass;
}

[numthreads(8, 8, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
	if (DTid.x >= TargetSize.x || DTid.y >= TargetSize.y)
		return;

	RWTexture2D<float2> Target = ResourceDescriptorHeap[ResIdTarget];

	if (FirstPass)
	{
		Texture2D<float> Depth = ResourceDescriptorHeap[ResIdSource];
		float depth = Depth[DTid.xy];
		Target[DTid.xy] = float2(depth, depth);
		return;
	}

	RWTexture2D<float2> Source = ResourceDescriptorHeap[ResIdSource];

	// Last texel of an odd sized source also covers the remaining row/column, keeping coarser levels conservative
	uint2 start = DTid.xy * 2;
	uint2 end = start + 1;
	if (DTid.x == TargetSize.x - 1 && (SourceSize.x & 1))
		end.x++;
	if (DTid.y == TargetSize.y - 1 && (SourceSize.y & 1))
		end.y++;
	end = min(end, SourceSize - 1);

	float closest = 0;
	float farthest = 1;

	for (uint y = start.y; y <= end.y; y++)
	{
		for (uint x = start.x; x <= end.x; x++)
		{
			float2 bounds = Source[uint2(x, y)];
			closest = max(closest, bounds.x);
			farthest = min(farthest, bounds.y);
		}
	}

	Target[DTid.xy] = float2(closest, farthest);
}
