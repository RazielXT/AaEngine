#include "PostProcessCommon.hlsl"
#include "deferredVRT_denoiseCommon.hlsl"

float2 ViewportSizeInverse;
// Jitter change in full-res render pixels (Camera::getJitterDelta), motion vectors don't contain it
float2 JitterDelta;

Texture2D currentRays : register(t0);
Texture2D accumulatedRays : register(t1);
Texture2D<float2> motionVectors : register(t2);
Texture2D<float> depthMap : register(t3);
Texture2D<float4> normalMap : register(t4);
Texture2D<float> ageTex : register(t5);
Texture2D<float> depthMapPrev : register(t6);
Texture2D<float4> normalMapPrev : register(t7);
Texture2D<float2> accumulatedMoments : register(t8);

static const float DepthSigma = 0.3f;
static const float NormalPower = 4.0f;
// Taps whose previous-frame surface matches worse than this are dropped from the bilinear fetch
// (same threshold the age pass uses to invalidate history).
static const float TapAcceptance = 0.1f;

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

float GeometryWeight(float refDepth, float3 refNormal, float sampleDepth, float3 sampleNormal)
{
	float depthDiff = abs(refDepth - sampleDepth) / max(refDepth, 1e-5f);
	float depthWeight = exp(-depthDiff / DepthSigma);

	float normalWeight = pow(saturate(dot(refNormal, sampleNormal)), NormalPower);

	return depthWeight * normalWeight;
}

// Bilinear history fetch where each of the 4 taps is weighted by how well its previous-frame
// surface matches the current pixel, then renormalized. Unlike a wider kernel this does not
// re-filter history every frame, so residual noise does not diffuse into low-frequency blotches.
// totalWeight == 0 means no tap belongs to the current surface (disocclusion).
float4 BilateralBilinearHistory(float2 uv, float refDepth, float3 refNormal, out float2 moments, out float totalWeight)
{
	float2 size = 1.0f / ViewportSizeInverse;
	float2 pos = uv * size - 0.5f;
	int2 base = int2(floor(pos));
	float2 f = pos - base;

	const int2 offsets[4] = { int2(0, 0), int2(1, 0), int2(0, 1), int2(1, 1) };
	const float bilinear[4] = { (1 - f.x) * (1 - f.y), f.x * (1 - f.y), (1 - f.x) * f.y, f.x * f.y };

	float4 weightedSum = 0;
	float2 weightedMoments = 0;
	totalWeight = 0;

	[unroll]
	for (int i = 0; i < 4; i++)
	{
		int2 tap = base + offsets[i];
		if (any(tap < 0) || any(tap >= int2(size)))
			continue;

		// GI texel p corresponds to full-res texel 2*p (top-left, matching the trace and
		// linearDepthDownsample2). Compare against the PREVIOUS frame surface that produced the history.
		int3 guideCoord = int3(tap * 2, 0);
		float sampleDepth = depthMapPrev.Load(guideCoord);
		float3 sampleNormal = normalMapPrev.Load(guideCoord).rgb;

		float geometry = GeometryWeight(refDepth, refNormal, sampleDepth, sampleNormal);
		if (geometry < TapAcceptance)
			continue;

		float w = bilinear[i] * geometry;
		weightedSum += accumulatedRays.Load(int3(tap, 0)) * w;
		weightedMoments += accumulatedMoments.Load(int3(tap, 0)) * w;
		totalWeight += w;
	}

	moments = 0;
	if (totalWeight <= 1e-5f)
		return 0;

	moments = weightedMoments / totalWeight;
	return weightedSum / totalWeight;
}

PSOutput PSMain(VS_OUTPUT input)
{
	float4 current = currentRays.Load(int3(input.Position.xy, 0));
	float luminance = GiLuminance(current.rgb);

	PSOutput output;
	output.color = current;
	output.moments = float2(luminance, luminance * luminance);

	// Age is 0 when the reprojected history is off-screen or geometrically invalid
	// (same depth/normal test as here, done in the age pass).
	float age = ageTex.Load(int3(input.Position.xy, 0));
	if (age < 0.5f)
		return output;

	float2 motionPixels = motionVectors.Load(int3(input.Position.xy * 2, 0)) + JitterDelta;
	float2 motionUV = motionPixels * ViewportSizeInverse * 0.5f;

	int3 guideCoord = int3(int2(input.Position.xy) * 2, 0);
	float refDepth = depthMap.Load(guideCoord);
	float3 refNormal = normalMap.Load(guideCoord).rgb;

	float2 reprojectedUV = input.TexCoord + motionUV;
	float2 historyMoments;
	float historyWeight;
	float4 accumulated = BilateralBilinearHistory(reprojectedUV, refDepth, refNormal, historyMoments, historyWeight);

	// If every tap was rejected, the reprojected history is invalid for this pixel
	// (typical on disocclusion edges when rotating the camera).
	if (historyWeight <= 1e-5f)
		return output;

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
