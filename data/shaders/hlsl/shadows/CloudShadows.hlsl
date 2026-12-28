#pragma once

#include "hlsl/sky/SkyParams.hlsl"

float getCloudCoverage(float4 worldPosition, SkyParams sky, CloudShadowParams clouds, SamplerState sampler)
{
	float4 projected = mul(worldPosition, clouds.CloudShadowMatrix);
	float2 uv = projected.xy / projected.w * float2(0.5, -0.5) + 0.5;
	if (any(uv < 0) || any(uv > 1))
		return 1;

	Texture2D<float> coverageMap = ResourceDescriptorHeap[clouds.TexIdCloudCoverage];
	return coverageMap.SampleLevel(sampler, uv, 0);
}


float getCloudTransmission(float4 worldPosition, SkyParams sky, CloudShadowParams clouds, SamplerState sampler)
{
	if (clouds.CloudShadowsEnabled == 0 || sky.SunDirection.y >= 0)
		return 1;

	float4 projected = mul(worldPosition, clouds.CloudShadowMatrix);
	float2 uv = projected.xy / projected.w * float2(0.5, -0.5) + 0.5;
	if (any(uv < 0) || any(uv > 1))
		return 1;

	Texture2D<float> coverageMap = ResourceDescriptorHeap[clouds.TexIdCloudCoverage];
	float coverage = coverageMap.SampleLevel(sampler, uv, 0);
	float edge = saturate(min(min(uv.x, uv.y), min(1 - uv.x, 1 - uv.y)) * 20);
	float ambient = lerp(0.55, 0.2, saturate(sky.CloudsDensity)) * lerp(1, 0.75, saturate(sky.CloudsAmount));
	return lerp(1, ambient, coverage * edge * saturate(-sky.SunDirection.y * 10));
}
