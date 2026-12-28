#define GRID_NO_PADDING
#define GRID_WATER_PADDING

//#include "hlsl/voxels/anisoSeparate/VoxelConeTracingCommon.hlsl"
#include "hlsl/postprocess/WorldReconstruction.hlsl"
#include "hlsl/grid/heightmapGridReconstruction.hlsl"
#include "hlsl/common/ResourceAccess.hlsl"
#include "hlsl/common/ShaderOutputs.hlsl"
#include "hlsl/sky/SkyParams.hlsl"
#include "hlsl/common/NormalDecoding.hlsl"
#include "hlsl/common/Srgb.hlsl"
#include "hlsl/water/waterCommon.hlsl"

float4x4 ViewProjectionMatrix;
float4x4 InvViewProjectionMatrix;
float3 WorldPosition;
float3 CameraPosition;
float WaterFade;
float3 WaterColor;
float WaterAspect;
float WaterDetailStrength;
float WaterDetailScale;
float WaterFlowSpeed;

float Time;
float2 ViewportSizeInverse;
uint TexIdHeightmap;
uint TexIdFlowmap;
uint TexIdNormal;
uint TexIdSceneDepthHigh;
uint TexIdCaustics;
uint TexIdMeshNormal;

#ifdef ENTITY_ID
uint EntityId;
#endif

cbuffer SkyParamsBuffer : register(b1)
{
	SkyParams Sky;
}
/*
cbuffer SceneVoxelInfo : register(b2)
{
	SceneVoxelCbuffer VoxelInfo;
};
*/

SamplerState LinearWrapSampler : register(s0);
SamplerState DepthSampler : register(s1);
SamplerState PointSampler : register(s2);
SamplerState LinearSampler : register(s3);

struct PSInput
{
	float4 position : SV_POSITION;
	float4 worldPosition : TEXCOORD0;
	float2 uv : TEXCOORD1;
};

StructuredBuffer<GridTileData> InstancingBuffer : register(t0);

PSInput VSMain(uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID)
{
	GridRuntimeParams p;
	p.cameraPos = CameraPosition;
	p.worldPos = WorldPosition;
	p.tileResolution = 33;

	GridVertexInfo info = ReadGridVertexInfo(InstancingBuffer[instanceID], vertexID, ResourceDescriptorHeap[TexIdHeightmap], LinearSampler, p);
	info.position.z = WorldPosition.z + (info.position.z - WorldPosition.z) * WaterAspect;

	PSInput result;
	result.worldPosition = info.position;
	result.position = mul(result.worldPosition, ViewProjectionMatrix);
	result.uv = info.uv;
	return result;
}

struct PSOutput
{
	float4 color : SV_Target0;
	float2 normal : SV_Target1;
};

float2 ReadDetailSlope(float2 uv)
{
	float3 n = DecodeNormalTexture(GetTexture2D(TexIdNormal).Sample(LinearWrapSampler, uv).rg);
	return n.xy / max(n.z, 0.1f);
}

float2 ReadFlowDetail(float2 worldXZ, float2 flow, float phase)
{
	const float cycleSeconds = 4.0f;
	float2 uv = (worldXZ - flow * (phase - 0.5f) * cycleSeconds * WaterFlowSpeed) * WaterDetailScale;
	float2 slope1 = ReadDetailSlope(uv);
	float2 slope2 = ReadDetailSlope(float2(-uv.y, uv.x) * 1.23f + 0.37f);
	return 0.5f * (slope1 + float2(slope2.y, -slope2.x));
}

float2 RippleSlope(float2 worldXZ, float2 direction, float wavelength, float amplitude, float speed)
{
	float frequency = 6.2831853f / wavelength;
	float phase = dot(worldXZ, direction) * frequency - Time * speed;
	return -direction * (amplitude * frequency * cos(phase));
}

float3 ReadWaterSurfaceNormal(PSInput input)
{
	float3 base = ReadGridNormal(ResourceDescriptorHeap[TexIdMeshNormal], LinearSampler, input.uv);
	float2 flow = GetTexture2D(TexIdFlowmap).Sample(LinearSampler, input.uv).xy + float2(0.15f, 0.09f);
	float phase1 = frac(Time * 0.25f);
	float phase2 = frac(phase1 + 0.5f);
	float weight = 1 - abs(2 * phase1 - 1);
	float2 detail = lerp(ReadFlowDetail(input.worldPosition.xz, flow, phase2),
		ReadFlowDetail(input.worldPosition.xz, flow, phase1), weight);

	float2 ripples = RippleSlope(input.worldPosition.xz, float2(0.8f, 0.6f), 4, 0.035f, 2.2f);
	ripples += RippleSlope(input.worldPosition.xz, float2(-0.6f, 0.8f), 1.7f, 0.012f, 3.5f);
	ripples += RippleSlope(input.worldPosition.xz, float2(0.28f, -0.96f), 0.8f, 0.004f, 5);
	float rippleFade = 1 - smoothstep(30, 150, length(input.worldPosition.xyz - CameraPosition));
	detail = (detail + ripples * rippleFade) * WaterDetailStrength;

	float3 reference = abs(base.x) < 0.9f ? float3(1, 0, 0) : float3(0, 0, 1);
	float3 tangent = normalize(reference - base * dot(reference, base));
	float3 bitangent = cross(tangent, base);
	float3 normal = tangent * detail.x + bitangent * detail.y + base;
	return normalize(float3(normal.x, max(normal.y, 0.001f), normal.z));
}

PSOutput PSMain(PSInput input)
{
	float2 ScreenUV = input.position.xy * ViewportSizeInverse;

	Texture2D DepthBufferHigh = GetTexture2D(TexIdSceneDepthHigh);
	float groundZ = DepthBufferHigh.Sample(DepthSampler, ScreenUV).r;
	float3 groundPosition = ReconstructWorldPosition(ScreenUV, max(groundZ, 1e-6f), InvViewProjectionMatrix);
	float groundDistance = length(input.worldPosition.xyz - groundPosition);

	//float3 voxelUV = (input.worldPosition.xyz-VoxelInfo.FarVoxels.Offset)/VoxelInfo.FarVoxels.WorldSize;
	//Texture3D voxelmap = ResourceDescriptorHeap[VoxelInfo.FarVoxels.TexId];
	//albedo.rgb *= max(0.1, (voxelmap.SampleLevel(LinearWrapSampler, voxelUV, 3).rgb + voxelmap.SampleLevel(LinearWrapSampler, voxelUV, 4).rgb * 2) * 10);

	float3 normal = ReadWaterSurfaceNormal(input);

	const float FadeDistance = max(WaterFade, 0.0001f);
	float fade = groundDistance / FadeDistance;

	float4 albedo;
	albedo.a = max(0.001f, saturate(fade));

	albedo.rgb = SrgbToLinear(WaterColor);

	PSOutput output;
	output.color = albedo;
	output.normal = normal.xz;

	/*float2 projSpeed = float2(1,1);
	float2 projOffset = Time * projSpeed * 10 / 8.f;
	float projScale = 0.05f;
	float projection = GetTexture2D(TexIdCaustics).Sample(LinearWrapSampler, (groundPosition.xy+groundPosition.z + projOffset)*projScale).r;
	projection *= GetTexture2D(TexIdCaustics).Sample(LinearWrapSampler, (groundPosition.xy+groundPosition.z + projOffset*-1.1)*projScale * 1.1).r;
	output.caustics = projection * 0.2 * (input.worldPosition.y - groundPosition.y) / 10;*/
	//output.caustics = 30*abs(GetTexture(TexIdHeightmap).Sample(LinearWrapSampler, input.uv + 0.005f).r - GetTexture(TexIdHeightmap).Sample(LinearWrapSampler, input.uv).r) * fade;

	return output;
}

#ifdef WIREFRAME

float4 PSMainWireframe(PSInput input) : SV_TARGET
{
	return float4(0.2,0.2,0.5,1);
}

#endif


#ifdef ENTITY_ID

EntityIdOutput PSMainEntityId(PSInput input)
{
	EntityIdOutput output;
	output.id = uint4(EntityId, 0, 0, 0);
	output.position = input.worldPosition;
	output.normal = float4(ReadGridNormal(ResourceDescriptorHeap[TexIdMeshNormal], LinearSampler, input.uv), 0);
	return output;
}

#endif
