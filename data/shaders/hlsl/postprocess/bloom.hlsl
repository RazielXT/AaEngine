#include "PostProcessCommon.hlsl"
#include "ExposureCommon.hlsl"

float2 ViewportSizeInverse;

Texture2D colorMap : register(t0);
Texture2D colorMap2 : register(t1);
Texture2D brightnessMap : register(t2);
SamplerState LinearSampler : register(s0);

static const float bloomSampleWeight[11] =
{
	0.01023664f,
	0.03086506f,
	0.04888703f,
	0.09208646f,
	0.14829802f,

	0.33939156f,

	0.14829802f,
	0.09208646f,
	0.04888703f,
	0.03086506f,
	0.01023664f
};

static const float bloomOffset[11] =
{
	-1.5,
	-1.1,
	-0.7,
	-0.4,
	-0.25,
	 0,
	 0.25,
	 0.4,
	 0.7,
	 1.1,
	 1.5
};

static const float bloomRadiusBright = 4;
static const float bloomRadiusDark = 8;

float4 PSBloomBlur(VS_OUTPUT input) : SV_TARGET
{
	float darkness = GetSceneDarkness(brightnessMap.Load(int3(0,0,0)).r);
	float bloomSize = lerp(bloomRadiusBright, bloomRadiusDark, darkness);
	float2 offsetSize = ViewportSizeInverse * bloomSize;

	float4 output = 0;
	for (int i = 0; i < 11; i++)
	{
#ifdef BLUR_Y
		float2 offset = float2(0, bloomOffset[i]);
#else
		float2 offset = float2(bloomOffset[i], 0);
#endif
		output += colorMap.Sample(LinearSampler, input.TexCoord + offsetSize * offset) * bloomSampleWeight[i];
	}

	return output;
}
