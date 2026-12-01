#include "PostProcessCommon.hlsl"
#include "deferredVRT_denoiseCommon.hlsl"

Texture2D<float2> momentsTex : register(t0);
Texture2D<float> ageTex : register(t1);
Texture2D<float> depthMap : register(t2);
Texture2D<float4> normalMap : register(t3);

static const float DepthSigma = 0.05f;
static const float NormalPower = 2.0f;

// Below this age the per-pixel moments are too few samples to trust, so they are gathered
// from a wider neighbourhood (as in SVGF). Older pixels still use a small 3x3 to stabilize the estimate.
static const float YoungAge = 4.0f;

// Luminance treated as black when computing relative noise, so pitch-dark pixels
// with tiny absolute noise don't request maximum blur.
static const float LuminanceFloor = 0.02f;

// Outputs relative noise of the accumulated history: stddev(history mean) / mean luminance.
float PSMain(VS_OUTPUT input) : SV_TARGET
{
	int2 pixel = int2(input.Position.xy);
	float age = ageTex.Load(int3(pixel, 0));

	// GI texel p corresponds to full-res guide texel 2*p (top-left, matching the trace)
	float refDepth = depthMap.Load(int3(pixel * 2, 0));
	float3 refNormal = normalMap.Load(int3(pixel * 2, 0)).rgb;

	int radius = age < YoungAge ? 2 : 1;

	float2 weightedMoments = 0;
	float totalWeight = 0;

	[unroll]
	for (int y = -2; y <= 2; y++)
	{
		[unroll]
		for (int x = -2; x <= 2; x++)
		{
			if (max(abs(x), abs(y)) > radius)
				continue;

			int2 tap = pixel + int2(x, y);
			float sampleDepth = depthMap.Load(int3(tap * 2, 0));
			float3 sampleNormal = normalMap.Load(int3(tap * 2, 0)).rgb;

			float depthDiff = abs(refDepth - sampleDepth) / max(refDepth, 1e-5f);
			float w = exp(-depthDiff / DepthSigma) * pow(saturate(dot(refNormal, sampleNormal)), NormalPower);

			weightedMoments += momentsTex.Load(int3(tap, 0)) * w;
			totalWeight += w;
		}
	}

	if (totalWeight <= 1e-5f)
		return 0;

	float2 moments = weightedMoments / totalWeight;
	float sampleVariance = max(moments.y - moments.x * moments.x, 0.0f);

	// Variance of the history mean shrinks with the number of independent frames accumulated
	// (ReSTIR reuse makes consecutive frames correlated, so they count less)
	float independentSamples = max(HistorySampleCount(age) / HistoryCorrelationFrames(age), 1.0f);
	float meanStddev = sqrt(sampleVariance / independentSamples);

	return meanStddev / max(moments.x, LuminanceFloor);
}
