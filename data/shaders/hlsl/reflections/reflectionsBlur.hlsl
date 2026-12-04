#include "hlsl/postprocess/PostProcessCommon.hlsl"
#include "hlsl/reflections/reflectionsCommon.hlsl"

// Separable bilateral blur, radius follows per pixel roughness (sigma stored in reflection data)

Texture2D<float4> ReflectionColor : register(t0);
Texture2D<float4> ReflectionData : register(t1);

static const int BLUR_TAPS = 8;

float4 PSMain(VS_OUTPUT input) : SV_TARGET
{
	const int2 pixel = int2(input.Position.xy);
	const float4 center = ReflectionColor.Load(int3(pixel, 0));
	const float4 data = ReflectionData.Load(int3(pixel, 0));

	if (!HasReflector(data) || data.x < MIN_BLUR_SIGMA)
		return center;

#ifdef BLUR_VERTICAL
	const int2 axis = int2(0, 1);
#else
	const int2 axis = int2(1, 0);
#endif

	const float sigma = data.x;
	const float stride = max(1.0f, 1.5f * sigma / BLUR_TAPS);
	const float depthTolerance = data.y * REFLECTION_DEPTH_TOLERANCE;

	float4 sum = center;
	float weightSum = 1;

	[unroll]
	for (int k = 1; k <= BLUR_TAPS; k++)
	{
		const int offset = int(round(k * stride));
		const float spatialWeight = exp(-0.5f * (offset * offset) / (sigma * sigma));

		[unroll]
		for (int side = -1; side <= 1; side += 2)
		{
			// out of bounds loads return 0, rejected as no reflector
			const int2 tap = pixel + axis * offset * side;
			const float4 tapData = ReflectionData.Load(int3(tap, 0));

			if (!HasReflector(tapData) || IsWaterReflector(tapData) != IsWaterReflector(data))
				continue;

			const float weight = spatialWeight * exp(-abs(tapData.y - data.y) / depthTolerance);
			sum += ReflectionColor.Load(int3(tap, 0)) * weight;
			weightSum += weight;
		}
	}

	return sum / weightSum;
}
