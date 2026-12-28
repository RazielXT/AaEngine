#include "PostProcessCommon.hlsl"
#include "WorldReconstruction.hlsl"
#include "hlsl/shadows/ShadowsPssm.hlsl"
#include "hlsl/shadows/CloudShadows.hlsl"
#include "hlsl/sky/SkyColor.hlsl"
#include "hlsl/common/ResourceAccess.hlsl"
#include "hlsl/common/ShaderOutputs.hlsl"

float4x4 InvViewProjectionMatrix;
float3 CameraPosition;
uint ResId;

cbuffer SkyParamsBuffer : register(b1)
{
	SkyParams Sky;
}

cbuffer CloudShadowParamsBuffer : register(b2)
{
	CloudShadowParams Clouds;
}

Texture2D colorMap : register(t0);
Texture2D normalMap : register(t1);
Texture2D<float> depthMap : register(t2);
Texture2D<float> ssaoMap : register(t3);
#ifndef NO_GI
Texture2D giMap : register(t4);
#endif

SamplerState ShadowSampler : register(s0);
SamplerState LinearSampler : register(s1);

float GetMaterialShadowFadeDistance(uint materialId)
{
	// Distances are in world units along the light direction.
	switch (materialId)
	{
	case GBUFFER_MATERIAL_GRASS: return 0.5f;
	case GBUFFER_MATERIAL_TREE: return 3.0f;
	default: return 0.0f;
	}
}

float4 PSMain(VS_OUTPUT input) : SV_TARGET
{
	float4 albedo = colorMap.Load(int3(input.Position.xy, 0));
	float emmisive = albedo.w;
	float4 normalData = normalMap.Load(int3(input.Position.xy, 0));
	float3 worldNormal = normalData.rgb;

	if (all(worldNormal == float3(0,0,0))) return float4(albedo.rgb,0);

	float dotLighting = saturate(dot(-Sky.SunDirection, worldNormal));
	//dotLighting *= dotLighting;

	float depth = depthMap.Load(int3(input.Position.xy, 0)).r;
	float4 worldPosition = float4(ReconstructWorldPosition(input.TexCoord, depth, InvViewProjectionMatrix), 1);
	float camDistance = length(CameraPosition - worldPosition.xyz);

	float softShadowDistance = GetMaterialShadowFadeDistance(DecodeMaterialId(normalData.w));
	float directShadow = getPssmShadow(worldPosition, camDistance, dotLighting, ShadowSampler, Sky, softShadowDistance);
	directShadow *= saturate(-10 * Sky.SunDirection.y);
	directShadow *= getCloudTransmission(worldPosition, Sky, Clouds, LinearSampler);

	float ssao = ssaoMap.Sample(LinearSampler, input.TexCoord);

	//float3 skyColor = getSkyColor(-worldNormal, Sky, LinearSampler);
	//float3 giLighting = 0.05f * abs(dot(-Sky.SunDirection, worldNormal)) + skyColor * 0.1f;

	float sunAboveBand = smoothstep(-0.2f, 0.05f, -Sky.SunDirection.y);
	float3 ambientSourceDirection = lerp(Sky.MoonDirection, Sky.SunDirection, sunAboveBand);
	ambientSourceDirection.y = abs(ambientSourceDirection.y);
	float3 skyColor = getSkyColor(-worldNormal, Sky, LinearSampler);
	float3 giLighting = skyColor * max(0.1, saturate(Sky.SunDirection.y * 10)) + (0.03f + sunAboveBand * 0.03f) * abs(dot(-ambientSourceDirection, worldNormal));

#ifndef NO_GI
	giLighting = lerp(giMap.Load(int3(input.Position.xy, 0)).rgb, giLighting, saturate((camDistance - 100) / 100));
#endif

	float3 lighting = dotLighting * Sky.SunColor * directShadow + giLighting + emmisive * 10;

	lighting *= lerp(ssao, 1, saturate((lighting.r + lighting.g + lighting.b) / 3));
	//lighting *= ssao;

	float4 finalColor = float4(albedo.rgb * lighting, 1);

	float3 fogPosCheck = worldPosition.xyz;
	//fogPosCheck.y = 0;
	float3 fogAtmDir = normalize(CameraPosition - fogPosCheck);
	fogAtmDir.y = saturate(fogAtmDir.y);
	float3 fogColor = getSkyColor(fogAtmDir, Sky, LinearSampler);

	float fogDensity = 0.000000003;
	camDistance *= 8;
	float fogFactor = 1.0 - exp(-camDistance * camDistance * fogDensity);
	finalColor.rgb = lerp(finalColor.rgb, fogColor, fogFactor);


/*
	float fogDensity = 0.000000001;
	float fogHeight = 0;
	float heightFalloff = 0.0035f;

	float heightDiff = worldPosition.y - fogHeight;
	float fogFactor = exp(-heightDiff * heightFalloff);
	fogFactor = 1.0 - exp(-camDistance * fogDensity * fogFactor);
	fogFactor = max(fogFactor, 1.0 - exp(-camDistance * camDistance * fogDensity));
	finalColor.rgb = lerp(finalColor.rgb, fogColor, fogFactor);
*/

#ifdef VRT_RAY_HEATMAP
	finalColor.rgb = lerp(giLighting.rgb, finalColor.rgb, 0.01f);
#endif

#ifdef DEBUG_PSSM_SHADOW
	finalColor.rgb = lerp(directShadow.rrr, finalColor.rgb, 0.01f);
#endif

#ifdef DEBUG_PSSM_SHADOW_INDEX
	float3 shadowIndex = getPssmShadowIndex(worldPosition, camDistance / 8.f, dotLighting, ShadowSampler, Sky);
	finalColor.rgb = lerp(shadowIndex * directShadow.rrr, finalColor.rgb, 0.01f);
#endif

	return finalColor;
}
