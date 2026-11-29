#include "PostProcessCommon.hlsl"

float2 ViewportSizeInverse;

SamplerState LinearBorderSampler : register(s0);
SamplerState PointSampler : register(s1);

Texture2D colorTex : register(t0);
Texture2D<float> depthMap : register(t1);
Texture2D<float4> normalMap : register(t2);
Texture2D<float> noiseTex : register(t3);

// Relaxed bilateral parameters compared to accumulation (DepthSigma=0.1, NormalPower=8)
static const float DepthSigma = 0.05f;
static const float NormalPower = 2.0f;

// Tap spacing (in half-res texels) is driven by the measured relative noise of the history
// (deferredVRT_variance): noisy pixels, e.g. dim flat surfaces, get wide blur at any age,
// clean pixels pass through with full detail.
// Two H+V iterations of this 9-tap kernel have sigma ~2.7 * step, which reduces white noise
// by ~1 / (9.7 * step); the step is chosen so the remaining relative noise ~ TargetRelativeNoise.
static const float TargetRelativeNoise = 0.03f;
static const float NoiseToStepScale = 1.0f / (9.7f * TargetRelativeNoise);
static const float MaxStepScale = 1.5f;
// Below this spacing the kernel is effectively identity and the pixel is passed through.
static const float MinStepScale = 0.15f;

#define KERNEL_RADIUS 4
static const float spatialKernel[9] = { 0.028, 0.066, 0.124, 0.179, 0.206, 0.179, 0.124, 0.066, 0.028 };

float BilateralWeight(float refDepth, float3 refNormal, float sampleDepth, float3 sampleNormal, float spatialWeight)
{
	float depthDiff = abs(refDepth - sampleDepth) / max(refDepth, 1e-5f);
	float depthWeight = exp(-depthDiff / DepthSigma);

	float normalWeight = pow(saturate(dot(refNormal, sampleNormal)), NormalPower);

	return spatialWeight * depthWeight * normalWeight;
}

float4 PSMain(VS_OUTPUT input) : SV_TARGET
{
#ifdef BLUR_VERTICAL
	float2 dir = float2(0, 1);
#else
	float2 dir = float2(1, 0);
#endif

	float relativeNoise = noiseTex.Load(int3(input.Position.xy, 0));
	float stepScale = min(relativeNoise * NoiseToStepScale, MaxStepScale);
	if (stepScale < MinStepScale)
		return colorTex.Load(int3(input.Position.xy, 0));

	float2 step = dir * ViewportSizeInverse * stepScale;

	// The GI color is half-res (texel p == top-left full-res texel 2*p, matching the trace and
	// linearDepthDownsample2). The full-res depth/normal guide must sample that same texel 2*p,
	// not the half-res pixel center (which point-samples full-res texel 2*p+1).
	float2 depthUvOffset = -0.25f * ViewportSizeInverse;

	float refDepth = depthMap.Sample(PointSampler, input.TexCoord + depthUvOffset).r;
	float3 refNormal = normalMap.Sample(PointSampler, input.TexCoord + depthUvOffset).rgb;

	float4 weightedSum = 0;
	float totalWeight = 0;

	[unroll]
	for (int i = -KERNEL_RADIUS; i <= KERNEL_RADIUS; i++)
	{
		float2 sampleUV = input.TexCoord + step * i;
		float4 color = colorTex.Sample(LinearBorderSampler, sampleUV);

		float sampleDepth = depthMap.Sample(PointSampler, sampleUV + depthUvOffset).r;
		float3 sampleNormal = normalMap.Sample(PointSampler, sampleUV + depthUvOffset).rgb;

		float w = BilateralWeight(refDepth, refNormal, sampleDepth, sampleNormal, spatialKernel[i + KERNEL_RADIUS]);
		weightedSum += color * w;
		totalWeight += w;
	}

	return weightedSum / max(totalWeight, 1e-5f);
}
