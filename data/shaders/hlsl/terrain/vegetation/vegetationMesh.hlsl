#include "vegetationRendering.hlsl"
#include "hlsl/common/ResourceAccess.hlsl"
#include "hlsl/common/ShaderOutputs.hlsl"
#include "hlsl/common/MotionVectors.hlsl"
#include "hlsl/common/DebugColors.hlsl"

float4x4 ViewProjectionMatrix;
uint TexIdDiffuse;
float Time;
float3 MaterialColor;
#ifdef ENTITY_ID
#undef CHUNK_DEBUG_COLOR
uint EntityId;
#endif
#ifdef CHUNK_DEBUG_COLOR
float TileSize;
#endif

struct VSInput
{
	float3 position : POSITION;
	float3 normal : NORMAL;
	float2 uv : TEXCOORD0;
	uint instanceId : SV_InstanceID;
};

struct PSInput
{
	float4 position : SV_POSITION;
	float3 worldPosition : TEXCOORD0;
	float3 normal : TEXCOORD1;
	float2 uv : TEXCOORD2;
	nointerpolation uint seed : TEXCOORD3;
	nointerpolation uint fade : TEXCOORD4;
#ifdef CHUNK_DEBUG_COLOR
	nointerpolation uint chunkId : TEXCOORD6;
#endif
#ifdef VEGETATION_TREE_LEAF
	nointerpolation float random : TEXCOORD5;
#endif
};

#ifdef VERTEX_WAVE
float3 WindWave(float3 basePos, float swayFactor)
{
	const float3 WindDir = normalize(float3(-1, 0.25, 0));
	const float WindStrength = 0.2f;
	const float WindSpeed = 1;

	float timeWeight = WindSpeed * Time;
	float w1 = sin((basePos.x * 2 * 8 + basePos.z* 8 ) + timeWeight);
	float w2 = sin((basePos.z* 8  + basePos.y* 8 ) * 4.0 + timeWeight);
	float wind = w1 - w2;

	// Normalize to 0..1
	wind = wind * 0.5 + 0.5;

	float windOffset = wind * WindStrength * swayFactor;

	return basePos + WindDir * windOffset;
}
#endif

PSInput VSMain(VSInput input)
{
	VisibleVegetation visible = GetVisibleVegetation(input.instanceId);
	VegetationInfo info = GeometryBuffer[visible.instanceIndex];
	float2 yaw;
	sincos(info.rotation, yaw.x, yaw.y);
	PSInput output;
	output.worldPosition = VegetationMeshPosition(input.position, info, yaw);
#ifdef VERTEX_WAVE
	output.worldPosition = WindWave(output.worldPosition, 1 - input.uv.y);
#endif
	output.position = mul(float4(output.worldPosition, 1), ViewProjectionMatrix);
	output.normal = VegetationMeshNormal(input.normal, yaw);
	output.uv = input.uv;
	output.seed = info.seed;
	output.fade = visible.fade;
#ifdef CHUNK_DEBUG_COLOR
	output.chunkId = ChunkIdPosition2D(info.position, TileSize);
#endif
#ifdef VEGETATION_TREE_LEAF
	output.random = info.random;
#endif
	return output;
}

float4 SampleVegetation(PSInput input)
{
	VegetationDither(input.position.xy, input.seed, input.fade);
	float4 albedo = GetTexture2D(TexIdDiffuse).Sample(GetDynamicMaterialSamplerLinear(), input.uv);
#ifdef ALPHA_TEST
	if (albedo.a < 0.4)
		discard;
#endif
	return albedo;
}

GBufferOutput PSMain(PSInput input)
{
	float4 albedo = SampleVegetation(input);
#ifdef VEGETATION_TREE_LEAF
	albedo.rgb *= VegetationColorVariation(input.random);
#endif
	GBufferOutput output;
	output.albedo = float4(albedo.rgb * MaterialColor * 0.246f, 0);
#ifdef CHUNK_DEBUG_COLOR
	output.albedo.rgb = lerp(output.albedo.rgb, GetDebugColor(input.chunkId), 0.7f);
#endif
#ifdef VEGETATION_TREE_LEAF
	output.normals = float4(normalize(input.normal), EncodeMaterialId(GBUFFER_MATERIAL_TREE));
#else
	output.normals = float4(normalize(input.normal), 1);
#endif
	output.motionVectors = ZeroMotionVector();
	return output;
}

void PSMainDepth(PSInput input)
{
	SampleVegetation(input);
}

#ifdef ENTITY_ID
EntityIdOutput PSMainEntityId(PSInput input)
{
	SampleVegetation(input);
	EntityIdOutput output;
	output.id = uint4(EntityId, 0, 0, 0);
	output.position = float4(input.worldPosition, 0);
	output.normal = float4(normalize(input.normal), 0);
	return output;
}
#endif
