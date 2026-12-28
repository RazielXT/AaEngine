#include "ShadowsCommon.hlsl"
#include "hlsl/common/BlueNoise.hlsl"
#include "hlsl/common/DebugColors.hlsl"

float3 getCascadeShadow(float4 wp, uint ShadowIndex, float ShadowBias, float softShadowDistance, SamplerState sampler, SkyParams params)
{
	Texture2D<float> shadowmap = ResourceDescriptorHeap[params.TexIdShadowMap0 + ShadowIndex];
	float4 sunLookPos = mul(wp, params.ShadowMatrix[ShadowIndex]);
	sunLookPos.xy = sunLookPos.xy / sunLookPos.w;
	sunLookPos.xy /= float2(2, -2);
	sunLookPos.xy += 0.5;

	sunLookPos.z -= ShadowBias;

	// Orthographic depth gradient converts world-space distance to this cascade's depth range.
	float4x4 shadowMatrix = params.ShadowMatrix[ShadowIndex];
	float depthPerWorldUnit = length(float3(shadowMatrix._13, shadowMatrix._23, shadowMatrix._33));
	float shadow = CalcShadowTermSoftPCF(shadowmap, sampler, sunLookPos.z, sunLookPos.xy, 5, params.ShadowMapSize, params.ShadowMapSizeInv, softShadowDistance * depthPerWorldUnit);
	return float3(shadow, sunLookPos.xy);
}

float shadowBorderBlend(float2 uv, float edgeThreshold)
{
	// Calculate the distance from the UV coordinates to the nearest edge
	float left = uv.x;
	float right = 1.0 - uv.x;
	float top = uv.y;
	float bottom = 1.0 - uv.y;

	// Determine the minimum distance to an edge
	float minDist = min(min(left, right), min(top, bottom));

	// Perform linear interpolation (lerp) based on the dist / edgeThresholdance to the edge
	float alpha = saturate(minDist / edgeThreshold);

	return alpha;
}

float getPssmShadow(float4 wp, float cameraDistance, float dotView, SamplerState sampler, SkyParams params, float softShadowDistance)
{
	float biasSlopeAdjust = 1;

	if (dotView < 0.5)
		biasSlopeAdjust += (0.5 - dotView) * 5;

	uint ShadowIndex = 0;
	float ShadowBias[4] = { 0.00002, 0.00003, 0.0001, 0.0003 };
	float lerpPoint = cameraDistance / params.ShadowCascadeDistance0;

	if (params.ShadowCascadeDistance0 < cameraDistance)
	{
		ShadowIndex = 1;
		lerpPoint = (cameraDistance - params.ShadowCascadeDistance0) / (params.ShadowCascadeDistance1 - params.ShadowCascadeDistance0);
	}
	if (params.ShadowCascadeDistance1 < cameraDistance)
	{
		ShadowIndex = 2;
		lerpPoint = (cameraDistance - params.ShadowCascadeDistance1) / (params.ShadowCascadeDistance2 - params.ShadowCascadeDistance1);
	}
	if (params.ShadowCascadeDistance2 < cameraDistance)
	{
		ShadowIndex = 3;
		lerpPoint = (cameraDistance - params.ShadowCascadeDistance2) / (params.ShadowCascadeDistance3 - params.ShadowCascadeDistance1);
	}

	lerpPoint *= lerpPoint;

	/*float d = BlueNoise((wp.xz + wp.y) * 5);
	if (ShadowIndex < 3 && (lerpPoint - 0.5) > (d / 2))
		ShadowIndex++;*/

	float3 shadow = getCascadeShadow(wp, ShadowIndex, ShadowBias[ShadowIndex] * biasSlopeAdjust, softShadowDistance, sampler, params);
	float3 nextShadow = 1;

#ifdef CFG_SHADOW_HIGH
	if (ShadowIndex < 3)
		nextShadow = getCascadeShadow(wp, ShadowIndex + 1, ShadowBias[ShadowIndex + 1] * biasSlopeAdjust, softShadowDistance, sampler, params);
#else
	if (ShadowIndex < 3)
		lerpPoint = 0;
#endif

	if (ShadowIndex == 3)
	{
		// maximize last shadowmap coverage with falloff
		lerpPoint = min(lerpPoint * lerpPoint, 1 - shadowBorderBlend(saturate(shadow.yz), 0.25f));
		lerpPoint = pow(lerpPoint, 3);
		//lerpPoint = 0;
	}

	return lerp(shadow.x, nextShadow.x, lerpPoint);
}

float getPssmShadow(float4 wp, float cameraDistance, float dotView, SamplerState sampler, SkyParams params)
{
	return getPssmShadow(wp, cameraDistance, dotView, sampler, params, 0.0f);
}

float getPssmShadowFar(float4 wp, float cameraDistance, float dotView, SamplerState sampler, SkyParams params)
{
	float biasSlopeAdjust = 1;

	if (dotView < 0.5)
		biasSlopeAdjust += (0.5 - dotView) * 5;

	uint ShadowIndex = 3;
	float ShadowBias[4] = { 0.00002, 0.00003, 0.0001, 0.0003 };

	return getCascadeShadow(wp, ShadowIndex, ShadowBias[ShadowIndex] * biasSlopeAdjust, 0, sampler, params).x;
}

float3 getPssmShadowIndex(float4 wp, float cameraDistance, float dotView, SamplerState sampler, SkyParams params)
{
	float biasSlopeAdjust = 1;

	if (dotView < 0.5)
		biasSlopeAdjust += (0.5 - dotView) * 5;

	uint ShadowIndex = 0;
	float ShadowBias[4] = { 0.00002, 0.00003, 0.0001, 0.0003 };
	float lerpPoint = cameraDistance / params.ShadowCascadeDistance0;

	if (params.ShadowCascadeDistance0 < cameraDistance)
	{
		ShadowIndex = 1;
		lerpPoint = (cameraDistance - params.ShadowCascadeDistance0) / (params.ShadowCascadeDistance1 - params.ShadowCascadeDistance0);
	}
	if (params.ShadowCascadeDistance1 < cameraDistance)
	{
		ShadowIndex = 2;
		lerpPoint = (cameraDistance - params.ShadowCascadeDistance1) / (params.ShadowCascadeDistance2 - params.ShadowCascadeDistance1);
	}
	if (params.ShadowCascadeDistance2 < cameraDistance)
	{
		ShadowIndex = 3;
		lerpPoint = (cameraDistance - params.ShadowCascadeDistance2) / (params.ShadowCascadeDistance3 - params.ShadowCascadeDistance1);
	}

	lerpPoint *= lerpPoint;

	return GetDebugColor(ShadowIndex);
}