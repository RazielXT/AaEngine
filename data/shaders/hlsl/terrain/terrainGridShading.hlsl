#if defined(GRID_LOD_DEBUG) || defined(GRID_INDEX_DEBUG)
#define GRID_DEBUG_COLOR
#endif

#if defined(TERRAIN_SMOOTH)
#define GRID_SAMPLE_BICUBIC
#elif defined(TERRAIN_SMOOTH_FAST)
#define GRID_SAMPLE_FAST_BICUBIC
#endif

#include "hlsl/grid/heightmapGridReconstruction.hlsl"
#include "hlsl/common/ResourceAccess.hlsl"
#include "hlsl/common/MotionVectors.hlsl"
#include "hlsl/common/ShaderOutputs.hlsl"
#include "hlsl/common/Triplanar.hlsl"
#include "hlsl/common/DebugColors.hlsl"

float4x4 ViewProjectionMatrix;
float3 MaterialColor;
float3 CameraPosition;
float3 WorldPosition;
uint TexIdHeightmap;
uint TexIdNormalmap;
uint TexIdDiffuse;
uint TexIdGrass;
uint TexIdNormal;
uint TexIdGrassNormal;
uint TexIdSpread;

#ifdef ENTITY_ID
uint EntityId;
#endif

StructuredBuffer<GridTileData> InstancingBuffer : register(t0);

SamplerState LinearWrapSampler : register(s0);

struct PSInput
{
	precise float4 position : SV_POSITION;
	float4 worldPosition : TEXCOORD0;
	float2 uv : TEXCOORD1;
	nointerpolation uint normalmapId : TEXCOORD2;
	nointerpolation float inverseGridWidth : TEXCOORD3;
#ifdef GRID_DEBUG_COLOR
	float3 debugColor : TEXCOORD10;
#endif
};

PSInput VSMain(uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID)
{
	GridTileData tile = InstancingBuffer[instanceID];

	GridRuntimeParams p;
	p.cameraPos = CameraPosition;
	p.worldPos = WorldPosition;
	p.tileResolution = 33;

	GridVertexInfo info = ReadGridVertexInfo(tile, vertexID, ResourceDescriptorHeap[NonUniformResourceIndex(tile.HeightmapId)], LinearWrapSampler, p);

	float heightTexture = GetTexture2D(TexIdGrass).SampleLevel(LinearWrapSampler, info.uv * 50 * 10 / 8.f, 0).w;
	//info.position.y -= heightTexture * 0.25 - 0.2;

	PSInput result;
	result.worldPosition = info.position;
	result.position = mul(result.worldPosition, ViewProjectionMatrix);
	result.uv = info.uv;
	result.normalmapId = tile.NormalmapId;
	result.inverseGridWidth = 1.0 / tile.GridWidth;

#ifdef GRID_DEBUG_COLOR
	#ifdef GRID_LOD_DEBUG
		result.debugColor = (1 - 0.4 * info.morphMask) * GetDebugColor(9 - tile.lod);
	#elif defined(GRID_INDEX_DEBUG)
		result.debugColor = GetDebugColor(tile.GridIndex);
	#endif
#endif
	return result;
}


float3 CreateDistanceWeigths4(float camDistance, float distances[4], float scales[4])
{
	float lerpWeight = 1;
	float closeDetailUv = 1;
	float farDetailUv = scales[0];

	for (int i = 0; i < 3; i++)
	{
		lerpWeight = saturate((camDistance - distances[i]) / (distances[i + 1] - distances[i]));
		closeDetailUv = farDetailUv;
		farDetailUv = scales[i + 1];
		
		if (lerpWeight < 1.f)
			break;
	}
	
	return float3(closeDetailUv, farDetailUv, lerpWeight);
}

float4 ReadDistanceTexture(uint texId, SamplerState sampler, float2 uv, float3 weights)
{
	float4 normalTexClose = GetTexture2D(texId).Sample(sampler, uv * weights.x);
	float4 normalTex = GetTexture2D(texId).Sample(sampler, uv * weights.y);

	return float4(lerp(normalTexClose.rgb, normalTex.rgb, weights.z), normalTexClose.a);
}

float3 UnpackNormal(float3 n)
{
    return float3(n.xy * 2 - 1, n.z);
}

float3 BlendUDN(float3 n1, float3 n2)
{
    return normalize(float3(n1.xy + n2.xy, n1.z * n2.z));
}

float GetLayerWeight(float3 worldPos, float normalWeight, float rockAlpha)
{
	float heightWeight = saturate((worldPos.y - WorldPosition.y) / 1000.f);
	heightWeight = 1 - smoothstep(0.1, 0.6, heightWeight);
	return normalWeight * heightWeight + (1 - rockAlpha) * (0.2 + normalWeight * 0.3);
}

float GetRockWeight(float weightFunc, float layerBlendDistance)
{
	return smoothstep(0.23 - layerBlendDistance * 0.05, 0.26 + layerBlendDistance * 0.06, weightFunc);
}

float GetAltRockWeight(float weightFunc)
{
	return 1 - smoothstep(0.1, 0.2, weightFunc);
}

float GetTerrainParallaxDepth(float3 worldPos, float normalWeight, float rockAlpha, float layerBlendDistance)
{
	float w = GetLayerWeight(worldPos, normalWeight, rockAlpha);
	float rockWeight = GetRockWeight(w, layerBlendDistance);
	float altW = GetAltRockWeight(w);
	rockWeight = max(altW, rockWeight);
	// Replace this flat value with a sampled material height when one is available.
	const float materialHeight = 0.5;
	float height = (rockWeight) * 0.7 + materialHeight * 0.3;
	return height;
}

float3 TerrainParallaxOffset(float3 worldPos, float3 viewDir, float3 normal, float normalWeight,
	float layerBlendDistance, float triplanarScale, float fade,
	float3 positionDx, float3 positionDy, SamplerState sampler)
{
	float viewNormal = dot(viewDir, normal);
	if (fade <= 0 || viewNormal <= 0)
		return 0;

	const float heightScale = 0.05f;
	int layerCount = (int)ceil(lerp(24.0, 8.0, saturate(viewNormal)));
	float layerStep = 1.0 / layerCount;
	float3 rayOffset = -(viewDir - normal * viewNormal) * (heightScale * fade / max(viewNormal, 0.2));
	float3 blendWeights = GetTriplanarBlendWeights(normal);
	float initialRockAlpha = SampleTriplanarGrad(TexIdDiffuse, sampler, worldPos, blendWeights, triplanarScale, positionDx, positionDy).a;
	float previousDepth = GetTerrainParallaxDepth(worldPos, normalWeight, initialRockAlpha, layerBlendDistance);
	float currentDepth = previousDepth;
	float rayDepth = 0;

	[loop]
	for (int i = 0; i < layerCount && currentDepth > 0; ++i)
	{
		previousDepth = currentDepth;
		rayDepth += layerStep;
		float3 samplePos = worldPos + rayOffset * rayDepth;
		float rockAlpha = SampleTriplanarGrad(TexIdDiffuse, sampler, samplePos, blendWeights, triplanarScale, positionDx, positionDy).a;
		currentDepth = GetTerrainParallaxDepth(samplePos, normalWeight, rockAlpha, layerBlendDistance) - rayDepth;
	}

	float fraction = previousDepth / max(previousDepth - currentDepth, 0.00001);
	return rayOffset * max(0, rayDepth - layerStep + layerStep * saturate(fraction));
}

GBufferOutput PSMain(PSInput input)
{
	SamplerState sampler = GetDynamicMaterialSamplerLinear();
	float3 cameraView = CameraPosition - input.worldPosition.xyz;
	float camDistance = length(cameraView) * 8.f;

	GridTBN tbn = ReadGridTBN(ResourceDescriptorHeap[NonUniformResourceIndex(input.normalmapId)], sampler, input.uv);

	//float diffuseStepDistance[4] = { 0, 50, 2000, 6000 };
	//float diffuseStepScale[4] = { 4, 1.f/2, 1.f/5, 1.f/20 };
	//float3 diffuseDistanceWeights = CreateDistanceWeigths4(camDistance, diffuseStepDistance, diffuseStepScale);
	//float4 rockTexture = ReadDistanceTexture(TexIdDiffuse, sampler, texCoords, diffuseDistanceWeights);

	//float4 rockFarTexture = GetTexture(TexIdDiffuse).Sample(sampler, texCoords / 10.f);
	//float rockFarWeight = saturate((camDistance - 500) / 1000);
	float triplanarScale = 0.3f;
	float triplanarScaleFar = triplanarScale * 0.1;
	float rockDistanceWeight = saturate(camDistance / 300);
	float layerBlendDistance = saturate(rockDistanceWeight * rockDistanceWeight);
	float normalWeight = smoothstep(0.3, 1, tbn.N.y * tbn.N.y);
	float3 positionDx = ddx(input.worldPosition.xyz);
	float3 positionDy = ddy(input.worldPosition.xyz);

	// camDistance uses the terrain shader's 8x distance scale: fade from 8 to 24 world units.
	float parallaxFade = 1 - smoothstep(64, 192, camDistance);
	float3 viewDir = cameraView / max(length(cameraView), 0.0001);
	float3 offset = TerrainParallaxOffset(input.worldPosition.xyz, viewDir, tbn.N, normalWeight,
		layerBlendDistance, triplanarScale, parallaxFade, positionDx, positionDy, sampler);
	float3 materialPosition = input.worldPosition.xyz + offset;
	float2 texCoords = (input.uv + offset.xz * input.inverseGridWidth) * 50;

	float4 rockTextureNear = SampleTriplanar(TexIdDiffuse, sampler, materialPosition, tbn.N, triplanarScale);
	float4 rockTextureFar = SampleTriplanar(TexIdDiffuse, sampler, input.worldPosition.xyz, tbn.N, triplanarScaleFar);
	float4 rockTexture = lerp(rockTextureNear, rockTextureFar, rockDistanceWeight);

	float3 rock = rockTexture.rgb * float3(0.95, 1, 0.9) * 0.7;

	float4 grassTexture = GetTexture2D(TexIdGrass).Sample(sampler, texCoords * 10);

	float3 mud = (rockTexture.rgb + grassTexture.ggg) * 0.5 * float3(0.4, 0.2, 0.1) * 0.8; // Color for brown
	float3 grass = grassTexture.rgb * float3(0.5, 0.8, 0.55) * 0.45;

	float weightFunc = GetLayerWeight(materialPosition, normalWeight, rockTextureNear.w);
	float rockWeight = GetRockWeight(weightFunc, layerBlendDistance);
	float grassWeight = smoothstep(0.145 - layerBlendDistance * 0.05, 0.15, weightFunc * min(rockTextureNear.w, rockTextureFar.w) * 0.8);

	float3 albedoMid = lerp(mud, grass, grassWeight);
	float3 albedo = lerp(rock, albedoMid, rockWeight);
	//albedo *= pow(max(smoothstep(0.8, 0.01, 1 - rockWeight), smoothstep(0.1, 0.8, 1 - rockWeight)), 1);
	float grassDistanceWeight = saturate((camDistance - 50) / 800);
	float3 grassNormalTexture = lerp(GetTexture2D(TexIdGrassNormal).Sample(sampler, texCoords * 10), GetTexture2D(TexIdGrassNormal).Sample(sampler, texCoords * 2), grassDistanceWeight).rgb * 2 - 1;
	grassNormalTexture.y = -grassNormalTexture.y;
	float3 normal = normalize(
		tbn.T * grassNormalTexture.x +
		tbn.B * grassNormalTexture.y +
		tbn.N * grassNormalTexture.z
	);

	float3 rockNormalTextureNear = SampleTriplanarNormal(TexIdNormal, sampler, materialPosition, tbn.N, triplanarScale);
	float3 rockNormalTextureFar = SampleTriplanarNormal(TexIdNormal, sampler, input.worldPosition.xyz, tbn.N, triplanarScaleFar);
	//rockNormalTextureNear = (rockNormalTextureNear + rockNormalTextureFar) / 2;
	float3 rockNormalTexture = lerp(rockNormalTextureNear, rockNormalTextureFar, rockDistanceWeight);
	normal = lerp(rockNormalTexture, normal, grassWeight);

	//normal = BlendUDN(rockNormalTexture, normal * grassWeight);
	//N = BlendUDN(N, UnpackNormal(detailN) * detailWeight);
	normal = normalize(normal);

#ifdef GRID_DEBUG_COLOR
	albedo = lerp(albedo, input.debugColor, 0.7);
#endif

	GBufferOutput output;
	output.albedo = float4(albedo,0);
	output.normals = float4(normal, 1);
	output.motionVectors = ZeroMotionVector();
	return output;
}

#ifdef ENTITY_ID

EntityIdOutput PSMainEntityId(PSInput input)
{
	EntityIdOutput output;
	output.id = uint4(EntityId, 0, 0, 0);
	output.position = input.worldPosition;
	output.normal = float4(ReadGridNormal(ResourceDescriptorHeap[NonUniformResourceIndex(input.normalmapId)], LinearWrapSampler, input.uv), 0);
	return output;
}

#endif
