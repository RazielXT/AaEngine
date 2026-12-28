#include "hlsl/sky/SkyParams.hlsl"
#include "hlsl/common/ResourceAccess.hlsl"
#include "hlsl/common/MotionVectors.hlsl"
#include "hlsl/common/ShaderOutputs.hlsl"
#include "hlsl/common/Triplanar.hlsl"
#include "hlsl/common/DebugColors.hlsl"
#include "hlsl/common/Skinning.hlsl"

#ifdef GRASS_INSTANCED
#include "hlsl/terrain/grass/grassCommon.hlsl"
#endif

float4x4 ViewProjectionMatrix;
float4x4 PreviousWorldMatrix;
float4x4 WorldMatrix;
float3 MaterialColor;
uint TexIdDiffuse;
float3 CameraPosition;
#ifdef REFLECTIVE
float Reflectivity; // fills CameraPosition register padding, root constants are tight
#endif
uint2 ViewportSize;
#ifdef REFLECTIVE
float Roughness;
#endif
#ifdef VERTEX_WAVE
uint TexIdWind;
float Time;
float DeltaTime;
#endif

#ifdef ENTITY_ID
#undef CHUNK_DEBUG_COLOR
uint EntityId;
#endif

#ifdef CHUNK_DEBUG_COLOR
float TileSize;
#endif

#ifdef INSTANCED
StructuredBuffer<float4x4> InstancingBuffer : register(t0);
#endif

#ifdef GRASS_INSTANCED
StructuredBuffer<RenderGrassInfo> InstancingBuffer : register(t0);
#endif

struct VSInput
{
	float4 position : POSITION;
	float3 normal : NORMAL;
#ifndef NO_TEXTURE
	float2 uv : TEXCOORD;
#endif
#ifdef USE_VC
	float4 color : COLOR;
#endif
#if defined(INSTANCED) || defined(GRASS_INSTANCED)
	uint instanceID : SV_InstanceID;
#endif
#ifdef SKINNED
	SKINNING_VS_INPUT
#endif
};

struct PSInput
{
	float4 position : SV_POSITION;
	float3 normal : NORMAL;
#ifdef USE_VC
	float4 color : COLOR;
#endif
#ifndef NO_TEXTURE
	float2 uv : TEXCOORD0;
#endif
	float3 worldPosition : TEXCOORD1;
	float4 previousPosition : TEXCOORD2;
	float4 currentPosition : TEXCOORD3;
#ifdef CHUNK_DEBUG_COLOR
	uint chunkId : TEXCOORD4;
#endif
};

SamplerState LinearWrapSampler : register(s0);

#ifdef VERTEX_WAVE
float WindWaveFactor(float3 basePos, float time)
{
	//time = 0;
	const float3 WindDir = normalize(float3(-1, 0.25, 0));
	const float WindSpeed = 2 * 0.1;

	float2 windWorldUv = basePos.xz * 0.02 + WindDir.xz * WindSpeed * time;
	float wind = GetTexture2D1f(TexIdWind).SampleLevel(LinearWrapSampler,windWorldUv , 0);

	float2 windWorldUv2 = basePos.xz * 0.2 + WindDir.xz * WindSpeed * time * 2;
	wind += 0.3f * GetTexture2D1f(TexIdWind).SampleLevel(LinearWrapSampler,windWorldUv2, 0);

	//wind *= 2;
	wind -= 0.3f;

	return wind;
}

float3 WindWave_(float3 basePos, float swayFactor, float time)
{
	const float3 WindDir = normalize(float3(-1, 0.25, 0));
	const float WindStrength = 6 * 0.5f / 8.f;

	/*float timeWeight = WindSpeed * time;

	float w1 = sin((basePos.x * 2 * 8 + basePos.z* 8 ) + timeWeight);
	float w2 = sin((basePos.z* 8  + basePos.y* 8 ) * 4.0 + timeWeight);
	float wind = w1 - w2;

	// Normalize to 0..1
	wind = wind * 0.5 + 0.5;*/

	float wind = WindWaveFactor(basePos, time);

	float windOffset = wind * WindStrength * swayFactor;

	return basePos + WindDir * windOffset;
}

float3 WindWave(float3 objPos, float3 basePos, float swayFactor, float time)
{
	const float3 WindDir = normalize(float3(-1, 0.25, 0));
	const float WindStrength = 0.03f;
	const float WindSpeed = 3;

	float x = (2 * sin(WindSpeed * 1 * (objPos.x + objPos.y + objPos.z + time))) + 1;
	float z = (1 * sin(WindSpeed * 2 * (objPos.x + objPos.y + objPos.z + time))) + 0.5f;

	return basePos + WindStrength * swayFactor * float3(x, 0, z);
}

void ComputeBaseBend(float3 basePosOS, inout float3 vertexPosOS, float w)
{
	vertexPosOS.y -= dot(basePosOS.xz, basePosOS.xz) * (0.15 / 8.f) * w;
}

#endif

PSInput VSMain(VSInput input)
{
	PSInput result;

#if defined(INSTANCED) || defined(GRASS_INSTANCED)
	float bendScale = 1;
	#ifdef INSTANCED
		result.worldPosition = mul(input.position, InstancingBuffer[input.instanceID]).xyz;
		result.normal = normalize(mul(input.normal, (float3x3)InstancingBuffer[input.instanceID]));
	#else
		RenderGrassInfo grass = InstancingBuffer[input.instanceID];
		bendScale = grass.scale;
		result.worldPosition = mul(input.position.xyz, grass.RotationMatrix()) * grass.scale + grass.position + float3(0,0.1,0);
		result.normal = normalize(mul(input.normal, grass.RotationMatrix()));
	#endif

	#ifdef VERTEX_WAVE
		const float WaveFade = 200.f / 8.f;
		float waveWeight = saturate(1 - length(CameraPosition - result.worldPosition)/WaveFade) * (1-input.uv.y);
		ComputeBaseBend(input.position.xyz, result.worldPosition, waveWeight * bendScale * 6);
		float3 worldPositionNoWave = result.worldPosition;
		result.worldPosition = WindWave(grass.position, result.worldPosition, waveWeight, Time);
	#endif
	result.position = mul(float4(result.worldPosition,1), ViewProjectionMatrix);
	
	#ifdef VERTEX_WAVE
		float4 previousWorldPosition = float4(WindWave(grass.position, worldPositionNoWave, waveWeight, Time - DeltaTime), 1);
		result.previousPosition = mul(previousWorldPosition, ViewProjectionMatrix);
	#else
		result.previousPosition = result.position; // no support
	#endif
	result.currentPosition = result.position;
#else
	float4 localPosition = input.position;
	float3 localNormal = input.normal;
	float4 previousLocalPosition = input.position;
	#ifdef SKINNED
		float4x4 skin = GetSkinMatrix(input.boneIndices, input.boneWeights);
		localPosition = mul(input.position, skin);
		localNormal = mul(input.normal, (float3x3)skin);
		previousLocalPosition = mul(input.position, GetPreviousSkinMatrix(input.boneIndices, input.boneWeights));
	#endif

	result.worldPosition = mul(localPosition, WorldMatrix).xyz;
	#ifdef VERTEX_WAVE
		result.worldPosition.xyz = WindWave(result.worldPosition.xyz, 1-input.uv.y, Time);
	#endif
	result.position = mul(float4(result.worldPosition,1), ViewProjectionMatrix);
	result.normal = normalize(mul(localNormal, (float3x3)WorldMatrix));

	float4 previousWorldPosition = mul(previousLocalPosition, PreviousWorldMatrix);
	#ifdef VERTEX_WAVE
		previousWorldPosition.xyz = WindWave(previousWorldPosition.xyz, 1-input.uv.y, Time - DeltaTime);
	#endif
	result.previousPosition = mul(previousWorldPosition, ViewProjectionMatrix);
	result.currentPosition = result.position;
#endif

#ifdef USE_VC
	result.color = input.color;
#endif

#ifndef NO_TEXTURE
	result.uv = input.uv;
#endif

#ifdef CHUNK_DEBUG_COLOR
	#ifdef GRASS_INSTANCED
	result.chunkId = ChunkIdPosition2D(grass.position.xyz, TileSize);
	#else
	result.chunkId = 0;
	#endif
#endif

	return result;
}

GBufferOutput PSMain(PSInput input)
{
	SamplerState sampler = GetDynamicMaterialSamplerLinear();

#ifndef NO_TEXTURE

	#ifdef TRIPLANAR
	float4 albedoTex = SampleTriplanar(TexIdDiffuse, sampler, input.worldPosition, input.normal, 0.05);
	#else
	float4 albedoTex = GetTexture2D(TexIdDiffuse).Sample(sampler, input.uv);
	#endif

	#if defined(ALPHA_TEST) && !defined(FLAT_COLOR)
		if (albedoTex.a < 0.4)
			discard;
	#endif

	float3 albedo = albedoTex.rgb * MaterialColor;
#else
	float3 albedo = MaterialColor;
#endif

#ifdef CHUNK_DEBUG_COLOR
	albedo = lerp(albedo, GetDebugColor(input.chunkId), 0.7);
#endif

#if defined(WIND_DEBUG_COLOR) && defined(VERTEX_WAVE)
	albedo = lerp(albedo, WindWaveFactor(input.worldPosition, Time), 0.9);
#endif

#ifdef GRASS_INSTANCED
	albedo = lerp(albedo, MaterialColor, 0.05);
#endif

	GBufferOutput output;
	output.albedo = float4(albedo,0);
#ifdef CHUNK_DEBUG_COLOR
	output.albedo.a = 0.05;
#endif
#ifdef VEGETATION_SHADOW
	output.normals = float4(input.normal, EncodeMaterialId(GBUFFER_MATERIAL_GRASS));
#elif defined(VEGETATION_TREE_SHADOW)
	output.normals = float4(input.normal, EncodeMaterialId(GBUFFER_MATERIAL_TREE));
#elif defined(REFLECTIVE)
	output.normals = float4(input.normal, EncodeSurfaceReflection(Reflectivity, Roughness));
#else
	output.normals = float4(input.normal, 1);
#endif
	output.motionVectors = EncodeMotionVector(input.previousPosition, input.currentPosition, ViewportSize);
	return output;
}

#ifdef ENTITY_ID
EntityIdOutput PSMainEntityId(PSInput input)
{
#ifdef ALPHA_TEST
	SamplerState sampler = GetDynamicMaterialSamplerLinear();
	float4 albedoTex = GetTexture2D(TexIdDiffuse).Sample(sampler, input.uv);
	if (albedoTex.a < 0.4)
		discard;
#endif

	EntityIdOutput output;
	output.id = uint4(EntityId, 0, 0, 0);
	output.position = float4(input.worldPosition, 0);
	output.normal = float4(input.normal, 0);
	return output;
}
#endif

#ifdef DEPTH
void PSMainDepth(PSInput input)
{
#ifdef ALPHA_TEST
	SamplerState sampler = GetDynamicMaterialSamplerLinear();
	float4 albedoTex = GetTexture2D(TexIdDiffuse).Sample(sampler, input.uv);
	if (albedoTex.a < 0.4)
		discard;
#endif
}
#endif
