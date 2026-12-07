#include "PostProcessCommon.hlsl"

Texture2D<float> linearDepth : register(t0);

// Half-res texel p stores full-res texel 2*p (top-left of its 2x2 block), the same texel the GI is
// traced, accumulated and filtered at. Integer load avoids point-sampling exactly on a texel edge.
float PSMain(VS_OUTPUT input) : SV_TARGET
{
	uint width, height;
	linearDepth.GetDimensions(width, height);

	int2 fullPixel = min(int2(input.Position.xy) * 2, int2(width, height) - 1);
	return linearDepth.Load(int3(fullPixel, 0));
}
