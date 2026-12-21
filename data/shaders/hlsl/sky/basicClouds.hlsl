#include "hlsl/sky/SkyParams.hlsl"
#include "hlsl/sky/SkyColor.hlsl"
#include "hlsl/common/ResourceAccess.hlsl"

float4x4 ViewProjectionMatrix;
uint TexIdNoises;
uint TexIdNoisesLow;
float3 CameraPosition;
float Time;

cbuffer SkyParamsBuffer : register(b1)
{
	SkyParams Sky;
}

struct PSInput
{
	float4 position : SV_POSITION;
	float3 normal : NORMAL;
	float2 uv : TEXCOORD0;
	float3 worldPosition : TEXCOORD1;
};

SamplerState LinearWrapSampler : register(s0);

float GetHeight(float2 uv)
{
	float noiseHeight  = GetTexture2D(TexIdNoises).SampleLevel(LinearWrapSampler, (uv + Time * Sky.CloudsSpeed), 0).x;
	float noiseHeight2 = GetTexture2D(TexIdNoises).SampleLevel(LinearWrapSampler, (uv + Time * Sky.CloudsSpeed * 2.1) / 2, 0).z;
	return (noiseHeight + noiseHeight2 + Sky.CloudsAmount) / 2;
}

float borderBlend(float2 uv, float edgeThreshold)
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

PSInput VSMain(uint vertexID : SV_VertexID)
{
#ifdef CLOUD_SHADOWS
	const uint gridWidth = 64;
#else
	const uint gridWidth = 256;
#endif
	const float heightScale = 12;
	const float halfSize = 50;
	const float falloffRadius = 1;

	uint x = vertexID % gridWidth;
	uint y = vertexID / gridWidth;
	float2 uv = float2(x, y) / float2(gridWidth - 1, gridWidth - 1);
	float2 posXZ = uv * 2.0f - 1.0f; // [-1,1] range

	float dist = length(posXZ);
	//float falloff = exp(-pow(dist / falloffRadius, 2.0f)); // Gaussian
	float falloff = smoothstep(1.0f, 0.0f, dist / falloffRadius);
	float height = falloff * heightScale;

	const float scale = 1000 / 8.0f;
	float4 worldPosition = float4(posXZ.x * halfSize, height, posXZ.y * halfSize, 1);

	float noiseHeight = GetHeight(uv);
	noiseHeight *= borderBlend(uv, 0.05f);

	worldPosition.y += noiseHeight * 5 - 5;
	worldPosition.xyz *= scale;
	worldPosition.xz += CameraPosition.xz;

	PSInput result;
	result.uv = uv;
	result.worldPosition = worldPosition.xyz;
	result.position = mul(worldPosition, ViewProjectionMatrix);
	result.normal = normalize(float3(uv.x - 0.5f, 0.05f + noiseHeight, uv.y - 0.5f));

	return result;
}

struct PSOutput
{
	float4 albedo : SV_Target0;
};

float3 applyFog(float3 worldPosition, float3 baseColor)
{
	/*float3 fogAtmDir = normalize(CameraPosition - fogPosCheck);
	fogAtmDir.y = saturate(fogAtmDir.y);
	float3 fogColor = getSkyColor(fogAtmDir, Sky, LinearSampler);

	float fogDensity = 0.000000003;
	float fogFactor = 1.0 - exp(-camDistance * camDistance * fogDensity);
	finalColor.rgb = lerp(finalColor.rgb, fogColor, fogFactor);*/
	
	
	float3 fogAtmDir = normalize(CameraPosition - worldPosition);
	fogAtmDir.y = saturate(fogAtmDir.y);
	const float3 fogColor = getSkyColor(fogAtmDir, Sky, LinearWrapSampler);
	float camDistance = length(CameraPosition.xz - worldPosition.xz) * 4;

	float fogDensity = 0.000000003;
	float fogFactor = 1.0 - exp(-camDistance * camDistance * fogDensity);
	return lerp(baseColor.rgb, fogColor, fogFactor);
}

PSOutput PSMain(PSInput input)
{
	SamplerState sampler = GetDynamicMaterialSamplerLinear();

	float weight = GetTexture2D(TexIdNoises).Sample(sampler, (input.uv + Time * Sky.CloudsSpeed)).x + Sky.CloudsAmount * 0.5;
	float weight2 = GetTexture2D(TexIdNoises).Sample(sampler, (input.uv + Time * Sky.CloudsSpeed * 2.1) / 2).z + Sky.CloudsAmount * 0.5;
	weight = weight * weight2 * 3;

	float weightDetail = GetTexture2D(TexIdNoises).Sample(sampler, (input.uv + Time * Sky.CloudsSpeed * 0.81) * 10).z;
	weightDetail *= GetTexture2D(TexIdNoises).Sample(sampler, (input.uv + float2(0, 0.5) + Time * Sky.CloudsSpeed * 1.1331) * 9).z;
	weight = smoothstep(0.4, 1, (weight - weightDetail * 0.3));

#ifdef CLOUD_SHADOWS
	PSOutput output;
	output.albedo = float4(1, 1, 1, smoothstep(0, 0.5, weight));
	return output;
#else
	float eps = 0.01f;
	float h  = GetHeight(input.uv) + weightDetail * 0.05;
	float hx = GetHeight(input.uv + float2(eps, 0));
	float hy = GetHeight(input.uv + float2(0, eps));
	float3 dx = float3(eps, hx - h, 0);
	float3 dy = float3(0, hy - h, eps);
	float3 normal = cross(dy, dx);
	normal.y -= saturate(weight) * 0.001;
	normal = -normalize(normal);

	float sunAmbientTerm = lerp(0.02, 0.5, 1 - saturate(Sky.SunDirection.y * 5));
	float3 cameraDirection = normalize(CameraPosition - input.worldPosition);
	float normalDot = saturate(dot(cameraDirection, -normal) * 0.5 + 0.5);
	float3 globeNormal = input.normal;
	float normalWeight = saturate(abs(Sky.SunDirection.y) * 0.8 + 0.2 - Sky.CloudsDensity * 0.2);
	float3 finalNormal = normalize(lerp(globeNormal, normal, normalWeight + (1 - normalWeight) * saturate(normalDot * 0.8 - Sky.CloudsAmount * 0.8)));

	float faceLighting = dot(Sky.SunDirection, finalNormal);
	float lighting = saturate(faceLighting);
	float globeLighting = saturate(-dot(Sky.SunDirection, cameraDirection));
	float fullLighting = faceLighting * 0.5 + 0.5;
	float edgesLighting = normalDot * normalDot * (1 - weight);
	//edgesLighting = lerp(edgesLighting, edgesLighting*edgesLighting, Sky.CloudsDensity);

	float3 cloudAlbedo = lerp(1, float3(0.17,0.21,0.3), Sky.CloudsDensity);

	float3 cloudsColor = cloudAlbedo;
	{
		float3 cloudAmbient = lerp(fullLighting*fullLighting, fullLighting, abs(Sky.SunDirection.y));
		
		float ambientTerm = sunAmbientTerm * (0.2 + 0.5 * normalDot * normalDot);
		cloudAmbient = ambientTerm + cloudAmbient * (1 - ambientTerm);
		cloudAmbient += edgesLighting * (1 - ambientTerm);

		cloudsColor *= Sky.SunColor * cloudAmbient;
	}
	{
		float3 sunLighting = Sky.SunColor * saturate(edgesLighting + lighting);
		cloudsColor += cloudAlbedo * sunLighting;
	}
	cloudsColor = applyFog(input.worldPosition, cloudsColor * sunAmbientTerm);

	float alphaTex = weight;

	float3 finalColor = cloudsColor;
	//finalColor = Sky.SunColor * lerp((abs(Sky.SunDirection.y) * fullLighting * 0.5 + 0.2) * cloudAlbedo, cloudAlbedo, saturate(edgesLighting + lighting));
	//finalColor = fullLighting.xxx;

	PSOutput output;
	output.albedo = float4(finalColor, smoothstep(0,0.5,alphaTex));

	return output;
#endif
}