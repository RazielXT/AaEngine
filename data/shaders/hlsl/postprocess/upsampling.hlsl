#include "PostProcessCommon.hlsl"

float2 ViewportSizeInverse;

Texture2D<float4> LowColor : register(t0);
Texture2D<float> HighDepth : register(t1);
Texture2D<float> LowDepth : register(t2);
Texture2D<float4> HighNormal : register(t3);

SamplerState LinearSampler : register(s0);
SamplerState PointSampler : register(s1);

float4 BilateralUpsample(
	float HiDepth,
	float3 HiNormal,
	float4 LowDepths,
	float3 LowNormals[4],
	float4 LowColors[4])
{
	// Depth weights
	float sigma = 0.1; // tune this
	float4 depthDiff = abs(HiDepth - LowDepths) / max(HiDepth, 1e-3);
	float4 depthWeights = exp(-depthDiff / sigma);

	// Normal weights: use dot product similarity
	float4 normalWeights;
	normalWeights.x = pow(saturate(dot(HiNormal, LowNormals[0])), 8);
	normalWeights.y = pow(saturate(dot(HiNormal, LowNormals[1])), 8);
	normalWeights.z = pow(saturate(dot(HiNormal, LowNormals[2])), 8);
	normalWeights.w = pow(saturate(dot(HiNormal, LowNormals[3])), 8);

	// Combine depth + normal
	float4 weights = depthWeights * normalWeights;

	float threshold = 0.02; // tune
	for (int i = 0; i < 4; i++)
		if (abs(HiDepth - LowDepths[i]) > threshold)
		{
			weights[i] = 0;
		}

	float TotalWeight = dot(weights, 1.0);

	// No tap on this surface (thin/jittered edges): use the closest-depth tap instead of
	// dividing by a tiny weight, which used to fade the result toward black
	if (TotalWeight < 1e-3)
	{
		float4 diff = abs(HiDepth - LowDepths);
		int best = 0;
		[unroll]
		for (int j = 1; j < 4; j++)
			if (diff[j] < diff[best])
				best = j;
		return LowColors[best];
	}

	float4 WeightedSum = 0;
	WeightedSum += LowColors[0] * weights.x;
	WeightedSum += LowColors[1] * weights.y;
	WeightedSum += LowColors[2] * weights.z;
	WeightedSum += LowColors[3] * weights.w;

	return WeightedSum / TotalWeight;
}

float4 PS_UpsampleDepthAware(VS_OUTPUT input) : SV_Target
{
	// Integer addressing: low texel i holds the GI/depth of full-res texel 2*i (top-left of its block,
	// see deferredVRT_initDepth). The 2x2 low taps around full pixel n are i0 = n/2 and i0 + 1, i.e. full
	// texels 2*i0 <= n <= 2*i0 + 2. Uses the actual low-res size, which is floor(full/2) for odd render sizes.
	int2 pixel = int2(input.Position.xy);

	uint lowWidth, lowHeight, highWidth, highHeight;
	LowColor.GetDimensions(lowWidth, lowHeight);
	HighNormal.GetDimensions(highWidth, highHeight);
	int2 lowMax = int2(lowWidth, lowHeight) - 1;
	int2 highMax = int2(highWidth, highHeight) - 1;

	int2 i0 = pixel >> 1;
	const int2 offsets[4] = { int2(0, 0), int2(1, 0), int2(0, 1), int2(1, 1) };

	float4 lowColors[4];
	float4 LowDepths;
	float3 lowNormals[4];

	[unroll]
	for (int i = 0; i < 4; i++)
	{
		int2 lowPixel = min(i0 + offsets[i], lowMax);
		lowColors[i] = LowColor.Load(int3(lowPixel, 0));
		LowDepths[i] = LowDepth.Load(int3(lowPixel, 0));
		lowNormals[i] = normalize(HighNormal.Load(int3(min(lowPixel * 2, highMax), 0)).xyz);
	}

	float refDepth = HighDepth.Load(int3(pixel, 0));
	float3 refNormal = normalize(HighNormal.Load(int3(pixel, 0)).xyz);

	return BilateralUpsample(refDepth, refNormal, LowDepths, lowNormals, lowColors);
}