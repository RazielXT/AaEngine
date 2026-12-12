#include "PostProcessCommon.hlsl"
#include "deferredVRT_reprojectCommon.hlsl"

float2 ViewportSizeInverse;

cbuffer VgiReprojection : register(b1)
{
	VgiReprojectionParams Reproj;
};

Texture2D<float> agePrev : register(t0);
Texture2D<float2> motionVectors : register(t1);
Texture2D<float> depthMap : register(t2);
Texture2D<float4> normalMap : register(t3);
Texture2D<float> depthMapPrev : register(t4);
Texture2D<float4> normalMapPrev : register(t5);

float PSMain(VS_OUTPUT input) : SV_TARGET
{
	uint fullWidth, fullHeight;
	depthMap.GetDimensions(fullWidth, fullHeight);
	float2 fullSize = float2(fullWidth, fullHeight);

	// GI texel p holds full-res texel 2*p (top-left of its block, matching the trace)
	int2 pixel = int2(input.Position.xy);
	float2 motionPixels = motionVectors.Load(int3(pixel * 2, 0));
	VgiSurface surface = VgiCurrentSurface(Reproj, pixel, depthMap.Load(int3(pixel * 2, 0)), normalMap.Load(int3(pixel * 2, 0)).rgb, motionPixels, fullSize);

	// Previous half-res position of this texel's sample, including the jitter change
	float2 prevPos = float2(pixel) + (motionPixels + Reproj.JitterDelta) * 0.5f;

	int2 size = int2(round(1.0f / ViewportSizeInverse));
	int2 base = int2(floor(prevPos));
	float2 f = prevPos - base;

	const int2 offsets[4] = { int2(0, 0), int2(1, 0), int2(0, 1), int2(1, 1) };
	const float bilinear[4] = { (1 - f.x) * (1 - f.y), f.x * (1 - f.y), (1 - f.x) * f.y, f.x * f.y };

	// Same rule as the accumulation history fetch: history is valid if any of the 4 previous texels
	// around the reprojected position is on this surface. Age follows the closest accepted texel.
	float bestWeight = -1.0f;
	float prevAge = 0;

	[unroll]
	for (int i = 0; i < 4; i++)
	{
		int2 tap = base + offsets[i];
		if (any(tap < 0) || any(tap >= size))
			continue;

		if (!VgiHistoryMatches(Reproj, surface, tap, depthMapPrev.Load(int3(tap * 2, 0)), normalMapPrev.Load(int3(tap * 2, 0)).rgb, fullSize))
			continue;

		if (bilinear[i] > bestWeight)
		{
			bestWeight = bilinear[i];
			prevAge = agePrev.Load(int3(tap, 0));
		}
	}

	// No matching previous texel (off-screen or disocclusion) means fresh pixel
	if (bestWeight < 0.0f)
		return 0;

	// Each frame of motion resamples history (blurs along the motion direction) and magnified
	// surfaces stretch old texels, so a long history at speed reads as a motion-blur smear.
	// Limit history to about VgiMotionHistoryPixels of on-screen travel (half-res pixels).
	float speed = length(motionPixels + Reproj.JitterDelta) * 0.5f;
	float maxAge = speed > 1e-3f ? clamp(VgiMotionHistoryPixels / speed, VgiMinMovingAge, 255.0f) : 255.0f;

	return min(prevAge + 1.0f, maxAge);
}
