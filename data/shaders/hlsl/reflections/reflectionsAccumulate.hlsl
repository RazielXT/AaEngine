#include "hlsl/postprocess/PostProcessCommon.hlsl"
#include "hlsl/reflections/reflectionsCommon.hlsl"

float4x4 ReprojectionMatrix;
float DeltaTime;

Texture2D currentMap : register(t0);
Texture2D accMap : register(t1);
Texture2D reflectionData : register(t2);

SamplerState LinearSampler : register(s0);

float4 PSMain(VS_OUTPUT input) : SV_TARGET
{
	const int2 pixel = int2(input.Position.xy);
	const float4 current = currentMap.Load(int3(pixel, 0));
	const float4 data = reflectionData.Load(int3(pixel, 0));

	if (!HasReflector(data))
		return 0;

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

	return lerp(current, accumulated, saturate(0.25f - DeltaTime * 5));
}
