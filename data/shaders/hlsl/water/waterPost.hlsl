#include "hlsl/postprocess/PostProcessCommon.hlsl"
#include "hlsl/postprocess/WorldReconstruction.hlsl"
#include "hlsl/sky/SkyParams.hlsl"
#include "hlsl/common/BlueNoise.hlsl"
#include "hlsl/common/SceneRenderingState.hlsl"
#include "hlsl/common/ShaderOutputs.hlsl"
#include "hlsl/reflections/reflectionsCommon.hlsl"
#include "hlsl/water/waterCommon.hlsl"
#include "hlsl/shadows/ShadowsPssm.hlsl"
#include "hlsl/sky/SkyColor.hlsl"
#include "hlsl/shadows/CloudShadows.hlsl"

float4x4 InvViewProjectionMatrix;
float4x4 ViewProjectionMatrix;
float3 CameraPosition;
uint ResId; // Enables descriptor heap indexing alongside bound postprocess textures.
float2 ViewportSizeInverse;

Texture2D sceneTexture : register(t0);
Texture2D<float4> waterTexture : register(t1);
Texture2D reflectionsTexture : register(t2);
Texture2D<float2> waterNormal : register(t3);
Texture2D depthTexture : register(t4);
Texture2D waterDepthTexture : register(t5);
Texture2D godrayTexture : register(t6);

StructuredBuffer<SceneRenderingStateParams> SceneRenderingState : register(t7);

Texture2D sceneNormalTexture : register(t8);
Texture2D reflectionData : register(t9);

cbuffer SkyParamsBuffer : register(b1)
{
	SkyParams Sky;
}

cbuffer CloudShadowParamsBuffer : register(b2)
{
	CloudShadowParams Clouds;
}

SamplerState LinearSampler : register(s0);
SamplerState LinearBorderSampler : register(s1);
SamplerState DepthSampler : register(s2);
SamplerState ShadowSampler : register(s3);
SamplerState LinearWrapSampler : register(s4);

float3 getSceneWorldPosition(float2 ScreenUV)
{
	float worldZ = depthTexture.Sample(DepthSampler, ScreenUV).r;
	return ReconstructWorldPosition(ScreenUV, max(worldZ, 1e-6f), InvViewProjectionMatrix);
}

float3 getWaterWorldPosition(float2 ScreenUV)
{
	float worldZ = waterDepthTexture.Sample(DepthSampler, ScreenUV).r;
	return ReconstructWorldPosition(ScreenUV, worldZ, InvViewProjectionMatrix);
}

float getWaterSunVisibility(float3 position, float3 normal)
{
	float sunAboveHorizon = saturate(-Sky.SunDirection.y * 10);
	if (sunAboveHorizon <= 0)
		return 0;

	float NdotL = saturate(dot(normal, -Sky.SunDirection));
	return saturate(getPssmShadowFar(float4(position, 1), length(position - CameraPosition),
		NdotL, ShadowSampler, Sky)) * sunAboveHorizon * (1 - getCloudCoverage(float4(position, 1), Sky, Clouds, LinearSampler));
}

float3 getWaterAmbient(float3 normal)
{
	return getSkyColor(normal, Sky, LinearWrapSampler) * 0.35f;
}

float3 getUnderwaterScattering(float3 cameraVector, float distance, float visibilityDistance)
{
	float3 position = CameraPosition + cameraVector * min(distance, visibilityDistance) * 0.5f;
	float depth = max(0, SceneRenderingState[0].UnderwaterDepth - (position.y - CameraPosition.y));
	float sunPath = depth / max(-Sky.SunDirection.y, 0.1f);
	float sunVisibility = getWaterSunVisibility(position, float3(0, 1, 0));
	float cosTheta = dot(cameraVector, -Sky.SunDirection);
	const float g = 0.35f;
	float phase = (1 - g * g) / pow(1 + g * g - 2 * g * cosTheta, 1.5f);
	float3 ambient = getWaterAmbient(float3(0, 1, 0));
	float3 sunlight = Sky.SunColor * sunVisibility * WaterTransmittance(sunPath) * (0.5f * phase);
	return SceneRenderingState[0].WaterColor * (ambient + sunlight);
}

float3 getWaterLighting(float3 cameraVector, float3 normal, float roughness, float sunVisibility)
{
	float3 V = -cameraVector;
	float3 L = -Sky.SunDirection;
	float3 halfVector = L + V;
	float3 H = halfVector / max(length(halfVector), 1e-6f);
	float NdotV = max(saturate(dot(normal, V)), 1e-4f);
	float NdotL = saturate(dot(normal, L));
	float NdotH = saturate(dot(normal, H));
	float VdotH = saturate(dot(V, H));
	// Include the sun's angular extent instead of a vanishing point-light highlight.
	float alpha = max(roughness * roughness, 0.0093f);
	float alphaSquared = alpha * alpha;
	float denominator = NdotH * NdotH * (alphaSquared - 1) + 1;
	float distribution = alphaSquared / (3.14159265f * denominator * denominator);
	float k = roughness * roughness * 0.5f;
	float visibilityV = NdotV / (NdotV * (1 - k) + k);
	float visibilityL = NdotL / (NdotL * (1 - k) + k);
	float f0 = WaterFresnel(1, false);
	float fresnel = f0 + (1 - f0) * pow(1 - VdotH, 5);
	return Sky.SunColor * sunVisibility * (distribution * visibilityV * visibilityL * fresnel / (4 * NdotV));
}

// Bilinear upsample from half res using only taps of the same reflector type,
// opaque taps also have to match reflector distance (camDistance <= 0 skips the distance test)
float4 upsampleReflection(float2 uv, bool water, float camDistance, out float weightSum)
{
	float2 halfResSize;
	reflectionsTexture.GetDimensions(halfResSize.x, halfResSize.y);

	float2 halfResCoord = uv * halfResSize - 0.5f;
	int2 base = int2(floor(halfResCoord));
	float2 f = halfResCoord - base;

	float4 sum = 0;
	weightSum = 0;

	[unroll]
	for (int y = 0; y < 2; y++)
	{
		[unroll]
		for (int x = 0; x < 2; x++)
		{
			int2 tap = base + int2(x, y);
			float4 data = reflectionData.Load(int3(tap, 0));

			if (!HasReflector(data) || IsWaterReflector(data) != water)
				continue;

			float weight = (x ? f.x : 1 - f.x) * (y ? f.y : 1 - f.y) + 0.001f;
			if (camDistance > 0)
				weight *= exp(-abs(data.y - camDistance) / (camDistance * REFLECTION_DEPTH_TOLERANCE));

			sum += reflectionsTexture.Load(int3(tap, 0)) * weight;
			weightSum += weight;
		}
	}

	return weightSum > 0 ? sum / weightSum : 0;
}

// Opaque reflective surface not covered by water, reflections are traced only for front-most reflector
float3 applyOpaqueReflection(int2 pixel, float2 uv, float3 sceneColor, float3 cameraVector, float camDistance)
{
	float4 normalData = sceneNormalTexture.Load(int3(pixel, 0));
	if (all(normalData.xyz == 0))
		return sceneColor;

	float reflectivity, roughness;
	DecodeSurfaceReflection(normalData.w, reflectivity, roughness);
	if (reflectivity <= 0)
		return sceneColor;

	float weightSum;
	float3 reflection = upsampleReflection(uv, false, camDistance, weightSum).rgb;
	if (weightSum < 1e-5f)
		return sceneColor;

	float3 normal = normalize(normalData.xyz);
	float NdotV = saturate(dot(normal, -cameraVector));
	float fresnel = reflectivity + (1 - reflectivity) * pow(1 - NdotV, 5) * (1 - roughness);

	return lerp(sceneColor, reflection, fresnel);
}

float2 getRefractionUV(float2 uv, float3 surfacePosition, float3 direction, float distance)
{
	float4 clip = mul(float4(surfacePosition + direction * distance, 1), ViewProjectionMatrix);
	if (clip.w <= 0)
		return uv;

	float2 refractedUV = float2(0.5f + 0.5f * clip.x / clip.w, 0.5f - 0.5f * clip.y / clip.w);
	if (any(refractedUV < 0) || any(refractedUV > 1))
		return uv;

	float waterDepth = waterDepthTexture.Sample(DepthSampler, refractedUV).r;
	float sceneDepth = depthTexture.Sample(DepthSampler, refractedUV).r;
	if (waterTexture.SampleLevel(LinearSampler, refractedUV, 0).a <= 0 || sceneDepth > waterDepth)
		return uv;

	return refractedUV;
}

float4 PSWaterApply(VS_OUTPUT input) : SV_TARGET
{
	int2 pixel = int2(input.Position.xy);
	bool underwater = SceneRenderingState[0].Underwater == 1.0f;
	bool hasWater = waterTexture.Load(int3(pixel, 0)).a > 0;
	float3 scenePosition = getSceneWorldPosition(input.TexCoord);
	float camDistance = max(length(scenePosition - CameraPosition), 1e-4f);
	float3 cameraVector = (scenePosition - CameraPosition) / camDistance;
	float3 sceneColor = sceneTexture.SampleLevel(LinearSampler, input.TexCoord, 0).rgb;
	float visibilityDistance = SceneRenderingState[0].WaterVisibilityDistance;
	float3 scattering = float3(0, 0, 0);
	float3 finalColor;

	if (hasWater)
	{
		float3 surfacePosition = getWaterWorldPosition(input.TexCoord);
		float surfaceDistance = max(length(surfacePosition - CameraPosition), 1e-4f);
		cameraVector = (surfacePosition - CameraPosition) / surfaceDistance;
		float3 normal = DecodeWaterNormal(waterNormal.Load(int3(pixel, 0)));
		float roughness = WaterFilteredRoughness(waterNormal, waterTexture, pixel, normal);
		float3 facingNormal = dot(normal, cameraVector) > 0 ? -normal : normal;
		float fresnel = WaterFresnel(saturate(dot(-cameraVector, facingNormal)), underwater);
		float eta = underwater ? WATER_IOR : 1.0f / WATER_IOR;
		float3 refractionDirection = refract(cameraVector, facingNormal, eta);
		float2 refractionUV = input.TexCoord;
		if (fresnel < 1)
			refractionUV = getRefractionUV(input.TexCoord, surfacePosition, refractionDirection,
				length(scenePosition - surfacePosition));

		sceneColor = sceneTexture.SampleLevel(LinearSampler, refractionUV, 0).rgb;
		float waterDistance = underwater ? surfaceDistance :
			length(getSceneWorldPosition(refractionUV) - surfacePosition);
		float3 transmittance = WaterTransmittance(waterDistance);
		float4 waterColor = waterTexture.Load(int3(pixel, 0));
		float sunVisibility = 0;
		if (underwater)
		{
			transmittance = WaterTransmittance(waterDistance, visibilityDistance);
			scattering = getUnderwaterScattering(cameraVector, waterDistance, visibilityDistance);
		}
		else
		{
			sunVisibility = getWaterSunVisibility(surfacePosition, normal);
			float NdotL = saturate(dot(normal, -Sky.SunDirection));
			scattering = waterColor.rgb * (getWaterAmbient(normal) + Sky.SunColor * NdotL * sunVisibility);
			// Alpha reaches one at WaterFade: fully extinguish the ground there.
			transmittance *= WaterVisibility(waterColor.a, 1);
		}

		float reflectionsWeight;
		float3 reflections = upsampleReflection(input.TexCoord, true, surfaceDistance, reflectionsWeight).rgb;
		// No matching water taps: never borrow reflections from an opaque neighbor.
		if (reflectionsWeight <= 0)
			reflections = scattering;

		if (underwater)
			finalColor = lerp(sceneColor, reflections, fresnel) * transmittance + scattering * (1 - transmittance);
		else
		{
			float3 transmitted = sceneColor * transmittance + scattering * (1 - transmittance);
			finalColor = lerp(transmitted, reflections, fresnel);
			finalColor += getWaterLighting(cameraVector, normal, roughness, sunVisibility);
		}
	}
	else
	{
		finalColor = applyOpaqueReflection(pixel, input.TexCoord, sceneColor, cameraVector, camDistance);
		if (underwater)
		{
			float3 transmittance = WaterTransmittance(camDistance, visibilityDistance);
			scattering = getUnderwaterScattering(cameraVector, camDistance, visibilityDistance);
			finalColor = finalColor * transmittance + scattering * (1 - transmittance);
		}
	}

	finalColor += godrayTexture.SampleLevel(LinearSampler, input.TexCoord, 0).xxx *
		Sky.SunColor * saturate(-Sky.SunDirection.y) * float(underwater);
	return float4(finalColor, 1);
}
