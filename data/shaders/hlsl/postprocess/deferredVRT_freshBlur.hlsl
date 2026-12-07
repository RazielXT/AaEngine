#include "PostProcessCommon.hlsl"

float2 ViewportSizeInverse;

Texture2D colorTex : register(t0);
// Half-res linear depth used by UpsampleDepthAware (texel p = full-res texel 2p). Using the same
// guide and rejection as the upsample keeps blurred GI on surfaces the upsample will accept.
Texture2D<float> lowDepthMap : register(t1);
Texture2D<float4> normalMap : register(t2);
Texture2D<float> noiseTex : register(t3);

static const float DepthSigma = 0.05f;     // relative linear depth
static const float DepthReject = 0.02f;    // absolute linear depth, same as the upsample threshold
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

float GeometryWeight(float refDepth, float3 refNormal, int2 texel, int2 highMax)
{
	float sampleDepth = lowDepthMap.Load(int3(texel, 0));
	float depthDiff = abs(refDepth - sampleDepth);
	if (depthDiff > DepthReject)
		return 0.0f;

	float3 sampleNormal = normalMap.Load(int3(min(texel * 2, highMax), 0)).rgb;
	return exp(-depthDiff / max(refDepth * DepthSigma, 1e-5f)) * pow(saturate(dot(refNormal, sampleNormal)), NormalPower);
}

float4 PSMain(VS_OUTPUT input) : SV_TARGET
{
#ifdef BLUR_VERTICAL
	const int axis = 1;
#else
	const int axis = 0;
#endif

	int2 pixel = int2(input.Position.xy);
	float4 center = colorTex.Load(int3(pixel, 0));

	float relativeNoise = noiseTex.Load(int3(pixel, 0));
	float stepScale = min(relativeNoise * NoiseToStepScale, MaxStepScale);
	if (stepScale < MinStepScale)
		return center;

	uint lowWidth, lowHeight, highWidth, highHeight;
	colorTex.GetDimensions(lowWidth, lowHeight);
	normalMap.GetDimensions(highWidth, highHeight);
	int lowMax = (axis == 0 ? int(lowWidth) : int(lowHeight)) - 1;
	int2 highMax = int2(highWidth, highHeight) - 1;

	float refDepth = lowDepthMap.Load(int3(pixel, 0));
	float3 refNormal = normalMap.Load(int3(min(pixel * 2, highMax), 0)).rgb;

	float4 weightedSum = 0;
	float totalWeight = 0;

	[unroll]
	for (int i = -KERNEL_RADIUS; i <= KERNEL_RADIUS; i++)
	{
		// Fractional tap position split into its two texels, each with its own geometry weight,
		// instead of a bilinear color fetch that blends across an edge under a single depth test
		float pos = float(pixel[axis]) + i * stepScale;
		int t0 = int(floor(pos));
		float f = pos - t0;

		[unroll]
		for (int k = 0; k < 2; k++)
		{
			int t = t0 + k;
			float lerpWeight = k == 0 ? 1.0f - f : f;
			if (lerpWeight <= 0.0f || t < 0 || t > lowMax)
				continue;

			int2 texel = pixel;
			texel[axis] = t;

			float w = spatialKernel[i + KERNEL_RADIUS] * lerpWeight * GeometryWeight(refDepth, refNormal, texel, highMax);
			weightedSum += colorTex.Load(int3(texel, 0)) * w;
			totalWeight += w;
		}
	}

	return totalWeight > 1e-5f ? weightedSum / totalWeight : center;
}
