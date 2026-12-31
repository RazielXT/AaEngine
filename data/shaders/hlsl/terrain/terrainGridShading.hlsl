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
uint TexIdRock;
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

static const float ROCK_TRIPLANAR_SCALE = 0.3;
static const float ROCK_TRIPLANAR_SCALE_FAR = ROCK_TRIPLANAR_SCALE * 0.1;
static const float ROCK_FAR_BLEND_DIST = 40.0;

static const float GRASS_BASE_UV_SCALE = 50.0;
static const float GRASS_NEAR_UV_MULT = 15.0;
static const float GRASS_FAR_UV_MULT = 2.0;
static const float GRASS_FAR_START_DIST = 7.0;
static const float GRASS_FAR_RANGE = 100.0;

static const float HEIGHT_FALLOFF_RANGE = 1000.0;

static const float PARALLAX_FADE_START = 8.0;
static const float PARALLAX_FADE_END = 24.0;
static const float PARALLAX_HEIGHT_SCALE = 0.05;
static const float PARALLAX_MIN_LAYERS = 8.0;
static const float PARALLAX_MAX_LAYERS = 24.0;

static const float3 ROCK_TINT = float3(0.67, 0.70, 0.63);
static const float3 MUD_TINT = float3(0.16, 0.08, 0.04);
static const float3 GRASS_TINT = float3(0.23, 0.35, 0.25);

struct TerrainLayerWeights
{
	float coverage;    // 0 = exposed rock, 1 = mud/grass cover
	float grassWeight; // 0 = mud, 1 = grass (within cover)
};

// Higher values mean flatter, lower-altitude, or recessed-rock areas that collect mud/grass.
float ComputeCoverMask(float3 worldPos, float normalWeight, float rockNearAlpha)
{
	float heightT = saturate((worldPos.y - WorldPosition.y) / HEIGHT_FALLOFF_RANGE);
	float heightWeight = 1.0 - smoothstep(0.1, 0.6, heightT);
	return normalWeight * heightWeight + (1.0 - rockNearAlpha) * (0.2 + normalWeight * 0.3);
}

// Single source of truth for layer blending, shared by both POM and final shading.
TerrainLayerWeights EvaluateTerrainLayers(
	float3 worldPos,
	float normalWeight,
	float rockNearAlpha,
	float rockFarAlpha,
	float blendExpand,
	out float coverMask)
{
	coverMask = ComputeCoverMask(worldPos, normalWeight, rockNearAlpha);

	TerrainLayerWeights layers;
	layers.coverage = smoothstep(0.23 - blendExpand * 0.05, 0.26 + blendExpand * 0.06, coverMask);
	// Still modulated by rock alphas until a dedicated mud/grass mask or heightmap is available.
	float grassSignal = coverMask * min(rockNearAlpha, rockFarAlpha) * 0.8;
	layers.grassWeight = smoothstep(0.12 - blendExpand * 0.05, 0.15, grassSignal);
	return layers;
}

float ComputeParallaxHeight(
	TerrainLayerWeights layers,
	float coverMask,
	float rockHeight,
	float mudHeight,
	float grassHeight)
{
	// Keeps the current recessed lip around the rock/cover transition.
	float steepRockRim = 1.0 - smoothstep(0.1, 0.2, coverMask);
	float macroHeight = max(steepRockRim, layers.coverage);

	// Per-layer surface height: once rock/mud/grass height maps are connected,
	// both rock->mud and mud->grass transitions automatically participate in POM.
	float coverHeight = lerp(mudHeight, grassHeight, layers.grassWeight);
	float detailHeight = lerp(rockHeight, coverHeight, layers.coverage);

	return macroHeight * 0.3 + detailHeight * 0.7;
}

float SampleTerrainParallaxHeight(
	float3 samplePos,
	float normalWeight,
	float3 triplanarWeights,
	float rockFarAlpha,
	float blendExpand,
	float3 positionDx,
	float3 positionDy,
	SamplerState sampler)
{
	float rockNearAlpha = SampleTriplanarGrad(TexIdRock, sampler, samplePos, triplanarWeights, ROCK_TRIPLANAR_SCALE, positionDx, positionDy).a;

	float coverMask;
	TerrainLayerWeights layers = EvaluateTerrainLayers(samplePos, normalWeight, rockNearAlpha, rockFarAlpha, blendExpand, coverMask);

	// Replace these flat values with sampled displacement/height channels when available:
	// e.g. rockHeight from TexIdSpread, grassHeight from TexIdGrass.a or a packed height map.
	const float rockHeight = 0;
	const float mudHeight = 1;
	const float grassHeight = 0;
	return ComputeParallaxHeight(layers, coverMask, rockHeight, mudHeight, grassHeight);
}

float3 ComputeTerrainParallaxOffset(
	float3 worldPos,
	float3 viewDir,
	float3 normal,
	float3 triplanarWeights,
	float normalWeight,
	float rockFarAlpha,
	float blendExpand,
	float fade,
	float3 positionDx,
	float3 positionDy,
	SamplerState sampler)
{
	float viewNormal = dot(viewDir, normal);
	if (fade <= 0.0 || viewNormal <= 0.0)
		return 0;

	int layerCount = (int)ceil(lerp(PARALLAX_MAX_LAYERS, PARALLAX_MIN_LAYERS, saturate(viewNormal)));
	float layerStep = 1.0 / layerCount;
	float3 rayOffset = -(viewDir - normal * viewNormal) * (PARALLAX_HEIGHT_SCALE * fade / max(viewNormal, 0.2));

	float previousDepth = SampleTerrainParallaxHeight(worldPos, normalWeight, triplanarWeights, rockFarAlpha, blendExpand, positionDx, positionDy, sampler);
	float currentDepth = previousDepth;
	float rayDepth = 0;

	[loop]
	for (int i = 0; i < layerCount && currentDepth > 0; ++i)
	{
		previousDepth = currentDepth;
		rayDepth += layerStep;
		float3 samplePos = worldPos + rayOffset * rayDepth;
		currentDepth = SampleTerrainParallaxHeight(samplePos, normalWeight, triplanarWeights, rockFarAlpha, blendExpand, positionDx, positionDy, sampler) - rayDepth;
	}

	float fraction = previousDepth / max(previousDepth - currentDepth, 0.00001);
	return rayOffset * max(0, rayDepth - layerStep + layerStep * saturate(fraction));
}

float3 DecodeGrassNormal(float3 encodedNormal, GridTBN tbn)
{
	float3 tangentNormal = encodedNormal * 2.0 - 1.0;
	tangentNormal.y = -tangentNormal.y;
	return normalize(
		tbn.T * tangentNormal.x +
		tbn.B * tangentNormal.y +
		tbn.N * tangentNormal.z
	);
}

GBufferOutput PSMain(PSInput input)
{
	SamplerState sampler = GetDynamicMaterialSamplerLinear();
	float3 worldPos = input.worldPosition.xyz;
	float3 cameraView = CameraPosition - worldPos;
	float camDistance = length(cameraView);
	float3 viewDir = cameraView / max(camDistance, 0.0001);

	GridTBN tbn = ReadGridTBN(ResourceDescriptorHeap[NonUniformResourceIndex(input.normalmapId)], sampler, input.uv);
	float3 triplanarWeights = GetTriplanarBlendWeights(tbn.N);

	// Pre-compute derivatives before dynamic POM flow for artifact-free SampleGrad calls.
	float3 positionDx = ddx(worldPos);
	float3 positionDy = ddy(worldPos);
	float2 baseGrassUv = input.uv * GRASS_BASE_UV_SCALE;
	float2 grassUvDx = ddx(baseGrassUv);
	float2 grassUvDy = ddy(baseGrassUv);

	float rockDistanceWeight = saturate(camDistance / ROCK_FAR_BLEND_DIST);
	float layerBlendDistance = rockDistanceWeight * rockDistanceWeight;
	float normalWeight = smoothstep(0.3, 1.0, tbn.N.y * tbn.N.y);
	float parallaxFade = 1.0 - smoothstep(PARALLAX_FADE_START, PARALLAX_FADE_END, camDistance);

	// Far rock is un-offset and also supplies the macro breakup alpha for grassWeight,
	// so sample it once before POM and reuse it in both raymarching and final shading.
	float4 rockFar = SampleTriplanarGrad(TexIdRock, sampler, worldPos, triplanarWeights, ROCK_TRIPLANAR_SCALE_FAR, positionDx, positionDy);

	float3 offset = ComputeTerrainParallaxOffset(
		worldPos, viewDir, tbn.N, triplanarWeights, normalWeight, rockFar.a,
		layerBlendDistance, parallaxFade, positionDx, positionDy, sampler);
	float3 materialPosition = worldPos + offset;
	float2 grassUv = (input.uv + offset.xz * input.inverseGridWidth) * GRASS_BASE_UV_SCALE;

	float4 rockNear = SampleTriplanarGrad(TexIdRock, sampler, materialPosition, triplanarWeights, ROCK_TRIPLANAR_SCALE, positionDx, positionDy);
	float4 rockTexture = lerp(rockNear, rockFar, rockDistanceWeight);

	float2 grassNearUv = grassUv * GRASS_NEAR_UV_MULT;
	float4 grassTexture = GetTexture2D(TexIdGrass).SampleGrad(sampler, grassNearUv, grassUvDx * GRASS_NEAR_UV_MULT, grassUvDy * GRASS_NEAR_UV_MULT);

	float coverMask;
	TerrainLayerWeights layers = EvaluateTerrainLayers(materialPosition, normalWeight, rockNear.a, rockFar.a, layerBlendDistance, coverMask);

	float3 rockAlbedo = rockTexture.rgb * ROCK_TINT * pow(1 - layers.coverage, 2);
	float3 mudAlbedo = (rockTexture.rgb + grassTexture.ggg) * MUD_TINT;
	float3 grassAlbedo = grassTexture.rgb * GRASS_TINT * pow(layers.grassWeight, 2);
	float3 albedo = lerp(rockAlbedo, lerp(mudAlbedo, grassAlbedo, saturate(layers.grassWeight + 0.15f)), layers.coverage);

	float grassDistanceWeight = saturate((camDistance - GRASS_FAR_START_DIST) / GRASS_FAR_RANGE);
	float3 grassNormalSample = GetTexture2D(TexIdGrassNormal).SampleGrad(sampler, grassNearUv, grassUvDx * GRASS_NEAR_UV_MULT, grassUvDy * GRASS_NEAR_UV_MULT).rgb;
	if (grassDistanceWeight > 0.0)
	{
		float2 grassFarUv = grassUv * GRASS_FAR_UV_MULT;
		float3 grassNormalFar = GetTexture2D(TexIdGrassNormal).SampleGrad(sampler, grassFarUv, grassUvDx * GRASS_FAR_UV_MULT, grassUvDy * GRASS_FAR_UV_MULT).rgb;
		grassNormalSample = lerp(grassNormalSample, grassNormalFar, grassDistanceWeight);
	}
	float3 grassNormal = DecodeGrassNormal(grassNormalSample, tbn);

	float3 rockNormalNear = SampleTriplanarNormalGrad(TexIdNormal, sampler, materialPosition, tbn.N, triplanarWeights, ROCK_TRIPLANAR_SCALE, positionDx, positionDy);
	float3 rockNormalFar = SampleTriplanarNormalGrad(TexIdNormal, sampler, worldPos, tbn.N, triplanarWeights, ROCK_TRIPLANAR_SCALE_FAR, positionDx, positionDy);
	float3 rockNormal = lerp(rockNormalNear, rockNormalFar, rockDistanceWeight);
	float3 normal = normalize(lerp(rockNormal, grassNormal, layers.grassWeight));

#ifdef GRID_DEBUG_COLOR
	albedo = lerp(albedo, input.debugColor, 0.7);
#endif

	GBufferOutput output;
	output.albedo = float4(albedo, 0);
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
