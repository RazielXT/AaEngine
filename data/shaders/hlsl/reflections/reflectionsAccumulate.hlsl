#include "hlsl/postprocess/PostProcessCommon.hlsl"
#include "hlsl/reflections/reflectionsCommon.hlsl"

float4x4 ReprojectionMatrix;
float DeltaTime;

Texture2D currentMap : register(t0);
Texture2D accMap : register(t1);
Texture2D reflectionData : register(t2);

SamplerState LinearSampler : register(s0);

// History weight per 60 fps frame, converted to frame rate independent exponential blend
static const float HISTORY_WEIGHT_60FPS = 0.9f;
// Widens the neighborhood clamp box, higher = more stable but more ghosting
static const float CLAMP_VARIANCE_SCALE = 1.25f;

float3 RGBToYCoCg(float3 c)
{
	return float3(
		0.25f * c.r + 0.5f * c.g + 0.25f * c.b,
		0.5f * c.r - 0.5f * c.b,
		-0.25f * c.r + 0.5f * c.g - 0.25f * c.b);
}

float3 YCoCgToRGB(float3 c)
{
	return float3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z);
}

float4 PSMain(VS_OUTPUT input) : SV_TARGET
{
	const int2 pixel = int2(input.Position.xy);
	const float4 current = currentMap.Load(int3(pixel, 0));
	const float4 data = reflectionData.Load(int3(pixel, 0));

	if (!HasReflector(data))
		return 0;

	// Neighborhood statistics of current frame (same reflector type only), used to reject stale history
	float4 m1 = 0;
	float4 m2 = 0;
	float count = 0;

	[unroll]
	for (int y = -1; y <= 1; y++)
	{
		[unroll]
		for (int x = -1; x <= 1; x++)
		{
			const int2 tap = pixel + int2(x, y);
			const float4 tapData = reflectionData.Load(int3(tap, 0));

			if (!HasReflector(tapData) || IsWaterReflector(tapData) != IsWaterReflector(data))
				continue;

			const float4 c = currentMap.Load(int3(tap, 0));
			const float4 v = float4(RGBToYCoCg(c.rgb), c.a);
			m1 += v;
			m2 += v * v;
			count += 1;
		}
	}

	m1 /= count;
	const float4 sigma = sqrt(max(m2 / count - m1 * m1, 0));
	const float4 boxMin = m1 - sigma * CLAMP_VARIANCE_SCALE;
	const float4 boxMax = m1 + sigma * CLAMP_VARIANCE_SCALE;

	// Reproject the exact reflector surface picked by tracing
	float4 clipPos;
	clipPos.x = input.TexCoord.x * 2 - 1;
	clipPos.y = 1 - input.TexCoord.y * 2;
	clipPos.z = data.w;
	clipPos.w = 1;

	float4 prevClipPos = mul(clipPos, ReprojectionMatrix);

	if (prevClipPos.w <= 0)
		return current;

	prevClipPos.xyz /= prevClipPos.w;
	float2 prevUV;
	prevUV.x = 0.5 + prevClipPos.x * 0.5;
	prevUV.y = 0.5 - prevClipPos.y * 0.5;

	if (any(prevUV < 0) || any(prevUV > 1))
		return current;

	float4 accumulated = accMap.SampleLevel(LinearSampler, prevUV, 0);

	float4 history = float4(RGBToYCoCg(accumulated.rgb), accumulated.a);
	history = clamp(history, boxMin, boxMax);
	accumulated = float4(YCoCgToRGB(history.rgb), history.a);

	const float historyWeight = pow(HISTORY_WEIGHT_60FPS, DeltaTime * 60.0f);

	return lerp(current, accumulated, historyWeight);
}
