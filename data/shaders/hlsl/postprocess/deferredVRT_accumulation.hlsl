#include "PostProcessCommon.hlsl"
#include "deferredVRT_denoiseCommon.hlsl"
#include "deferredVRT_reprojectCommon.hlsl"

float2 ViewportSizeInverse;

cbuffer VgiReprojection : register(b1)
{
	VgiReprojectionParams Reproj;
};

Texture2D currentRays : register(t0);
Texture2D accumulatedRays : register(t1);
Texture2D<float2> motionVectors : register(t2);
Texture2D<float> depthMap : register(t3);
Texture2D<float4> normalMap : register(t4);
Texture2D<float> ageTex : register(t5);
Texture2D<float> depthMapPrev : register(t6);
Texture2D<float4> normalMapPrev : register(t7);
Texture2D<float2> accumulatedMoments : register(t8);

// Firefly clamp: once history has enough frames for a reliable per-frame variance, the current
// frame luminance is limited to mean + FireflySigma * stddev. Moments keep the unclamped value
// so the clamp threshold stays honest and adapts to real lighting changes.
// Not used with ReSTIR: its output is already outlier-resistant and per-frame variance is low,
// so the clamp would clip legitimately bright reused samples and darken converged pixels.
#define FIREFLY_CLAMP !VRT_RESTIR
static const float FireflyMinAge = 4.0f;
static const float FireflySigma = 3.0f;

struct PSOutput
{
	float4 color : SV_Target0;
	float2 moments : SV_Target1; // luminance mean, luminance^2 mean (per-frame samples)
};

// Bilinear history fetch over the 4 previous texels around the reprojected position, keeping only
// texels whose previous-frame surface matches the current one (VgiHistoryMatches), renormalized.
// Unlike a wider kernel this does not re-filter history every frame, so residual noise does not
// diffuse into low-frequency blotches. totalWeight == 0 means disocclusion.
// allAccepted / colorMin / colorMax describe the 4 taps for the Catmull-Rom refinement.
float4 BilateralBilinearHistory(float2 prevPos, VgiSurface surface, float2 fullSize, out float2 moments, out float totalWeight,
	out bool allAccepted, out float4 colorMin, out float4 colorMax)
{
	int2 size = int2(round(1.0f / ViewportSizeInverse));
	int2 base = int2(floor(prevPos));
	float2 f = prevPos - base;

	const int2 offsets[4] = { int2(0, 0), int2(1, 0), int2(0, 1), int2(1, 1) };
	const float bilinear[4] = { (1 - f.x) * (1 - f.y), f.x * (1 - f.y), (1 - f.x) * f.y, f.x * f.y };

	float4 weightedSum = 0;
	float2 weightedMoments = 0;
	totalWeight = 0;
	allAccepted = true;
	colorMin = 1e30f;
	colorMax = -1e30f;

	[unroll]
	for (int i = 0; i < 4; i++)
	{
		int2 tap = base + offsets[i];
		if (any(tap < 0) || any(tap >= size) ||
			!VgiHistoryMatches(Reproj, surface, tap, depthMapPrev.Load(int3(tap * 2, 0)), normalMapPrev.Load(int3(tap * 2, 0)).rgb, fullSize))
		{
			allAccepted = false;
			continue;
		}

		float4 color = accumulatedRays.Load(int3(tap, 0));
		colorMin = min(colorMin, color);
		colorMax = max(colorMax, color);

		float w = bilinear[i];
		weightedSum += color * w;
		weightedMoments += accumulatedMoments.Load(int3(tap, 0)) * w;
		totalWeight += w;
	}

	moments = 0;
	if (totalWeight <= 1e-5f)
		return 0;

	moments = weightedMoments / totalWeight;
	return weightedSum / totalWeight;
}

float4 CatmullRomWeights(float f)
{
	float f2 = f * f;
	float f3 = f2 * f;
	return float4(-0.5f * f3 + f2 - 0.5f * f, 1.5f * f3 - 2.5f * f2 + 1.0f, -1.5f * f3 + 2.0f * f2 + 0.5f * f, 0.5f * f3 - 0.5f * f2);
}

// Sharper 4x4 Catmull-Rom history fetch. Bilinear resampling blurs history a little every frame
// of motion, which adds up into a smear along the motion direction at speed. Outer taps on other
// surfaces are dropped and the result is clamped to the inner taps' range to avoid ringing.
float4 CatmullRomHistory(float2 prevPos, VgiSurface surface, float2 fullSize, float4 colorMin, float4 colorMax, float4 fallback)
{
	int2 size = int2(round(1.0f / ViewportSizeInverse));
	int2 base = int2(floor(prevPos));
	float2 f = prevPos - base;

	float4 wx = CatmullRomWeights(f.x);
	float4 wy = CatmullRomWeights(f.y);

	float4 weightedSum = 0;
	float totalWeight = 0;

	[unroll]
	for (int y = 0; y < 4; y++)
	{
		[unroll]
		for (int x = 0; x < 4; x++)
		{
			int2 tap = base + int2(x - 1, y - 1);
			if (any(tap < 0) || any(tap >= size))
				continue;

			// Inner 2x2 was already validated by the bilinear fetch
			bool inner = x >= 1 && x <= 2 && y >= 1 && y <= 2;
			if (!inner && !VgiHistoryMatches(Reproj, surface, tap, depthMapPrev.Load(int3(tap * 2, 0)), normalMapPrev.Load(int3(tap * 2, 0)).rgb, fullSize))
				continue;

			float w = wx[x] * wy[y];
			weightedSum += accumulatedRays.Load(int3(tap, 0)) * w;
			totalWeight += w;
		}
	}

	if (totalWeight < 0.5f)
		return fallback;

	return clamp(weightedSum / totalWeight, colorMin, colorMax);
}

PSOutput PSMain(VS_OUTPUT input)
{
	float4 current = currentRays.Load(int3(input.Position.xy, 0));
	// A non-finite input would stick in history forever on static pixels (lerp keeps NaN)
	if (!all(isfinite(current)))
		current = 0;
	float luminance = GiLuminance(current.rgb);

	PSOutput output;
	output.color = current;
	output.moments = float2(luminance, luminance * luminance);

	// Age is 0 when the reprojected history is off-screen or geometrically invalid
	// (same depth/normal test as here, done in the age pass).
	float age = ageTex.Load(int3(input.Position.xy, 0));
	if (age < 0.5f)
		return output;

	uint fullWidth, fullHeight;
	depthMap.GetDimensions(fullWidth, fullHeight);
	float2 fullSize = float2(fullWidth, fullHeight);

	int2 pixel = int2(input.Position.xy);
	float2 motionPixels = motionVectors.Load(int3(pixel * 2, 0));
	VgiSurface surface = VgiCurrentSurface(Reproj, pixel, depthMap.Load(int3(pixel * 2, 0)), normalMap.Load(int3(pixel * 2, 0)).rgb, motionPixels, fullSize);

	// Previous half-res position of this texel's sample, including the jitter change
	float2 prevPos = float2(pixel) + (motionPixels + Reproj.JitterDelta) * 0.5f;
	float2 historyMoments;
	float historyWeight;
	bool allAccepted;
	float4 colorMin, colorMax;
	float4 accumulated = BilateralBilinearHistory(prevPos, surface, fullSize, historyMoments, historyWeight, allAccepted, colorMin, colorMax);

	// If every tap was rejected, the reprojected history is invalid for this pixel
	// (typical on disocclusion edges when rotating the camera). Corrupted history restarts too.
	if (historyWeight <= 1e-5f || !all(isfinite(accumulated)) || !all(isfinite(historyMoments)))
		return output;

	// Moments stay bilinear (they are statistics, not displayed)
	if (allAccepted)
		accumulated = CatmullRomHistory(prevPos, surface, fullSize, colorMin, colorMax, accumulated);

	if (FIREFLY_CLAMP && age >= FireflyMinAge)
	{
		float stddev = sqrt(max(historyMoments.y - historyMoments.x * historyMoments.x, 0.0f));
		float maxLuminance = historyMoments.x + FireflySigma * stddev;
		if (luminance > maxLuminance)
			current.rgb *= maxLuminance / luminance;
	}

	// Unbiased running mean: history holds 'age' frames, current frame gets weight 1/(age+1).
	// Raw (unblurred) samples go into history; spatial filtering is applied only for display.
	float alpha = max(1.0f / (age + 1.0f), 1.0f / MaxHistoryFrames);
	output.color = lerp(accumulated, current, alpha);
	output.moments = lerp(historyMoments, output.moments, alpha);
	return output;
}
