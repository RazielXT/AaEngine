#include "hlsl/sky/SkyParams.hlsl"
#include "hlsl/common/ResourceAccess.hlsl"
#include "hlsl/common/MotionVectors.hlsl"
#include "hlsl/common/ShaderOutputs.hlsl"
#include "hlsl/terrain/vegetation/vegetationRendering.hlsl"
#include "hlsl/common/DebugColors.hlsl"

float4x4 ViewProjectionMatrix;
uint2 ViewportSize;
float Time;
float DeltaTime;
float3 ViewCameraPosition;
uint TexIdDiffuse;
uint TexIdNormal;
uint TexIdDepth; // Depth atlas SRV index
float3 MaterialColor;

float3 ImpostorCenter;
float ImpostorSize;
float ImpostorGridSize;
float ImpostorDepthScale;
uint ImpostorParallelView;
static const float AlphaThreshold        = 0.35f;

#ifdef ENTITY_ID
#undef CHUNK_DEBUG_COLOR
uint EntityId;
#endif

#ifdef CHUNK_DEBUG_COLOR
float TileSize;
#endif

cbuffer SkyParamsBuffer : register(b1)
{
	SkyParams Sky;
}

struct PSInput
{
	float4 position      : SV_POSITION;
	float2 uv            : TEXCOORD0;
	nointerpolation float random : TEXCOORD1;
	float4 worldPosition : TEXCOORD2;
	float3 treeCenterWS  : TEXCOORD3;
	float3 viewDirWS     : TEXCOORD4;
	float  size          : TEXCOORD5;
	nointerpolation float2 yawSinCos : TEXCOORD6;
	nointerpolation uint seed : TEXCOORD8;
	nointerpolation uint fade : TEXCOORD9;
#ifdef CHUNK_DEBUG_COLOR
	uint chunkId : TEXCOORD7;
#endif
};

static const float2 coords[4] = {
	float2(1.0f, 1.0f),
	float2(0.0f, 1.0f),
	float2(1.0f, 0.0f),
	float2(0.0f, 0.0f)
};

// --- Hemi-Octahedral Helpers (Y-up, center = +Y, edges = horizon) ---
float2 VecToHemiOctahedron(float3 dir)
{
	dir.y = max(dir.y, 0.0f);
	dir = dot(dir, dir) > 1e-10f ? normalize(dir) : float3(0.0f, 0.0f, 1.0f);
	float denom = max(abs(dir.x) + abs(dir.y) + abs(dir.z), 1e-5f);
	float3 oct = dir / denom;
	float2 uv = float2(oct.x + oct.z, oct.x - oct.z) * 0.5f + 0.5f;
	return saturate(uv);
}

float3 HemiOctahedronToVec(float2 uv)
{
	float2 p = uv * 2.0f - 1.0f;
	float2 oct = float2(p.x + p.y, p.x - p.y) * 0.5f;
	float y = saturate(1.0f - abs(oct.x) - abs(oct.y));
	return normalize(float3(oct.x, y, oct.y));
}

void GetOctahedralFrames(
	float2 octUV,
	float gridSize,
	out float2 f0,
	out float2 f1,
	out float2 f2,
	out float3 weights)
{
	float2 p = octUV * (gridSize - 1.0f);
	float2 baseCell = min(floor(p), gridSize - 2.0f);
	float2 fracCell = p - baseCell;

	float2 offset1 = (fracCell.x > fracCell.y) ? float2(1.0f, 0.0f) : float2(0.0f, 1.0f);
	f0 = baseCell;
	f1 = baseCell + offset1;
	f2 = baseCell + float2(1.0f, 1.0f);

	weights.x = 1.0f - max(fracCell.x, fracCell.y);
	weights.y = abs(fracCell.x - fracCell.y);
	weights.z = min(fracCell.x, fracCell.y);
}

void GetFrameBasis(float3 direction, out float3 right, out float3 up)
{
	float3 upRef = dot(direction.xz, direction.xz) < 1e-10f ? float3(0.0f, 0.0f, 1.0f) : float3(0.0f, 1.0f, 0.0f);
	right = normalize(cross(upRef, direction));
	up = cross(direction, right);
}

float3 WorldToImpostor(float3 v, float2 yawSinCos)
{
	float s = yawSinCos.x;
	float c = yawSinCos.y;
	return float3(c * v.x - s * v.z, v.y, s * v.x + c * v.z);
}

float3 ImpostorToWorld(float3 v, float2 yawSinCos)
{
	float s = yawSinCos.x;
	float c = yawSinCos.y;
	return float3(c * v.x + s * v.z, v.y, c * v.z - s * v.x);
}

struct ImpostorSample
{
	float4 albedo;
	float3 normalOS;
};

float2 FrameAtlasUV(float2 cell, float2 uv)
{
	return (cell + clamp(uv, 0.01f, 0.99f)) / ImpostorGridSize;
}

ImpostorSample SampleFrame(SamplerState samp, float2 cell, float3 position, float3 ray)
{
	// The atlas's octahedral X and Z axes are swapped relative to its baked normals.
	float3 frameDir = HemiOctahedronToVec(cell / (ImpostorGridSize - 1.0f)).zyx;
	float3 right, up;
	GetFrameBasis(frameDir, right, up);
	float denominator = max(dot(ray, frameDir), 0.05f);
	// Intersect the camera ray with this capture's plane in normalized tree space.
	float3 projected = position - ray * (dot(position, frameDir) / denominator);
	float2 localUV = float2(dot(projected, right), -dot(projected, up)) + 0.5f;
	float2 gradX = ddx(localUV) / ImpostorGridSize;
	float2 gradY = ddy(localUV) / ImpostorGridSize;

	Texture2D depthTex = GetTexture2D(TexIdDepth);
	float depth = depthTex.SampleGrad(samp, FrameAtlasUV(cell, localUV), gradX, gradY).r;
	float3 depthOffset = ray * ((depth - 0.5f) * ImpostorDepthScale / denominator);
	localUV += float2(dot(depthOffset, right), -dot(depthOffset, up));

	float2 atlasUV = FrameAtlasUV(cell, localUV);
	float valid = all(localUV >= 0.0f) && all(localUV <= 1.0f) && dot(ray, frameDir) > 0.05f ? 1.0f : 0.0f;
	ImpostorSample result;
	result.albedo = GetTexture2D(TexIdDiffuse).SampleGrad(samp, atlasUV, gradX, gradY);
	result.albedo.a *= valid;
	result.normalOS = GetTexture2D(TexIdNormal).SampleGrad(samp, atlasUV, gradX, gradY).xyz * 2.0f - 1.0f;
	return result;
}

ImpostorSample SampleOctahedralImpostor(SamplerState samp, PSInput input)
{
	float2 f0, f1, f2;
	float3 w;
	float3 viewDir = WorldToImpostor(input.viewDirWS, input.yawSinCos);
	GetOctahedralFrames(VecToHemiOctahedron(viewDir.zyx), ImpostorGridSize, f0, f1, f2, w);

	float3 position = WorldToImpostor((input.worldPosition.xyz - input.treeCenterWS) / input.size, input.yawSinCos);
	float3 rayWS = ImpostorParallelView != 0 ? input.viewDirWS : normalize(ViewCameraPosition - input.worldPosition.xyz);
	float3 ray = WorldToImpostor(rayWS, input.yawSinCos);
	ImpostorSample s0 = SampleFrame(samp, f0, position, ray);
	ImpostorSample s1 = SampleFrame(samp, f1, position, ray);
	ImpostorSample s2 = SampleFrame(samp, f2, position, ray);

	// Empty views must not darken the color or contribute background normals.
	float3 coverage = w * float3(s0.albedo.a, s1.albedo.a, s2.albedo.a);
	float alpha = coverage.x + coverage.y + coverage.z;
	float invAlpha = rcp(max(alpha, 1e-5f));

	ImpostorSample result;
	result.albedo.rgb = (s0.albedo.rgb * coverage.x + s1.albedo.rgb * coverage.y + s2.albedo.rgb * coverage.z) * invAlpha;
	result.albedo.a = alpha;
	float3 normalAtlas = (s0.normalOS * coverage.x + s1.normalOS * coverage.y + s2.normalOS * coverage.z) * invAlpha;
	result.normalOS = ImpostorToWorld(normalAtlas, input.yawSinCos);
	return result;
}

PSInput VSMain(uint vertexIdx : SV_VertexId, uint instanceId : SV_InstanceID)
{
	PSInput output;

	float2 uv = coords[vertexIdx];
	VisibleVegetation visible = GetVisibleVegetation(instanceId);
	VegetationInfo v = GeometryBuffer[visible.instanceIndex];

	float2 yaw;
	sincos(v.rotation, yaw.x, yaw.y);
	float size = v.scale * ImpostorSize;
	float3 centerWS = v.position + VegetationRotate(ImpostorCenter * v.scale, yaw);
	float3 toCam = ImpostorParallelView != 0
		? normalize(-Sky.SunDirection)
		: normalize(ViewCameraPosition - centerWS);
	float3 camRightWS, camUpWS;
	GetFrameBasis(toCam, camRightWS, camUpWS);

	float2 offset = (uv - 0.5f) * size;
	float3 worldPos = centerWS + camRightWS * offset.x + camUpWS * offset.y;

	output.worldPosition = float4(worldPos, 1.0f);
	output.position      = mul(output.worldPosition, ViewProjectionMatrix);
	output.uv            = uv;
	output.random        = v.random;
	output.treeCenterWS  = centerWS;
	output.viewDirWS     = toCam;
	output.size          = size;
	output.yawSinCos = yaw;
	output.seed = v.seed;
	output.fade = visible.fade;

#ifdef CHUNK_DEBUG_COLOR
	output.chunkId = ChunkIdPosition2D(v.position.xyz, TileSize);
#endif

	return output;
}

float3 HemisphereNormal(float2 inputUv, float3 worldPosition)
{
	float3 worldNormal = ViewCameraPosition - worldPosition.xyz;
	float camDistance = length(worldNormal);
	worldNormal /= camDistance;

	float3 binormal = float3(0, 1, 0);
	float3 tangent = cross(binormal, worldNormal);
	binormal = cross(worldNormal,tangent);
	float3x3 tbn = float3x3(tangent, binormal, worldNormal);

	float2 uv = inputUv * 2.0 - 1; // now in [-1,1]
	float x = -uv.x;
	float y = -uv.y * 0.5 + 0.5;
	float z = sqrt(saturate(1.0 - x*x - y*y)); // hemisphere facing camera
	worldNormal = mul(float3(x, y, z), tbn);
	
	return worldNormal;
}

GBufferOutput PSMain(PSInput input)
{
	VegetationDither(input.position.xy, input.seed, input.fade);
	SamplerState colorSampler = GetDynamicMaterialSamplerLinear();
	ImpostorSample imp = SampleOctahedralImpostor(colorSampler, input);

	if (imp.albedo.a < AlphaThreshold) discard;

	float3 albedo = imp.albedo.rgb * MaterialColor;
	albedo *= VegetationColorVariation(input.random);

	// The blended atlas normal has been transformed to world space.
	float3 worldNormal = normalize(imp.normalOS);
	worldNormal = lerp(worldNormal, HemisphereNormal(input.uv, input.worldPosition.xyz), 0.3f);

#ifdef CHUNK_DEBUG_COLOR
	albedo = lerp(albedo, GetDebugColor(input.chunkId), 0.7);
#endif

	GBufferOutput output;
	output.albedo        = float4(albedo, 0.0f);
	output.normals       = float4(worldNormal, EncodeMaterialId(GBUFFER_MATERIAL_TREE));
	output.motionVectors = ZeroMotionVector();
	return output;
}

void PSMainDepth(PSInput input)
{
	VegetationDither(input.position.xy, input.seed, input.fade);
	SamplerState colorSampler = GetDynamicMaterialSamplerLinear();
	ImpostorSample imp = SampleOctahedralImpostor(colorSampler, input);
	if (imp.albedo.a < AlphaThreshold) discard;
}

#ifdef ENTITY_ID
EntityIdOutput PSMainEntityId(PSInput input)
{
	VegetationDither(input.position.xy, input.seed, input.fade);
	SamplerState colorSampler = GetDynamicMaterialSamplerLinear();
	ImpostorSample imp = SampleOctahedralImpostor(colorSampler, input);
	if (imp.albedo.a < AlphaThreshold) discard;

	EntityIdOutput output;
	output.id       = uint4(EntityId, 0, 0, 0);
	output.position = float4(input.worldPosition.xyz, 0.0f);
	output.normal   = float4(normalize(imp.normalOS), 0.0f);
	return output;
}
#endif
