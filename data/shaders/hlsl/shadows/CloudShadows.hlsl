#pragma once

cbuffer CloudShadowParamsBuffer : register(b2)
{
	float4x4 CloudShadowMatrix;
	uint TexIdCloudCoverage;
	float CloudShadowsEnabled;
	float2 CloudShadowPadding;
}

float getCloudTransmission(float4 worldPosition, SkyParams sky, SamplerState sampler)
{
	if (CloudShadowsEnabled == 0 || sky.SunDirection.y >= 0)
		return 1;

	float4 projected = mul(worldPosition, CloudShadowMatrix);
	float2 uv = projected.xy / projected.w * float2(0.5, -0.5) + 0.5;
	if (any(uv < 0) || any(uv > 1))
		return 1;

	Texture2D<float> coverageMap = ResourceDescriptorHeap[TexIdCloudCoverage];
	float coverage = coverageMap.SampleLevel(sampler, uv, 0);
	float edge = saturate(min(min(uv.x, uv.y), min(1 - uv.x, 1 - uv.y)) * 20);
	float ambient = lerp(0.55, 0.2, saturate(sky.CloudsDensity)) * lerp(1, 0.75, saturate(sky.CloudsAmount));
	return lerp(1, ambient, coverage * edge * saturate(-sky.SunDirection.y * 10));
}
