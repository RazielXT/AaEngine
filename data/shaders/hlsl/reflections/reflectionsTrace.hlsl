#include "hlsl/postprocess/WorldReconstruction.hlsl"
#include "hlsl/postprocess/PostProcessCommon.hlsl"
#include "hlsl/common/SceneRenderingState.hlsl"
#include "hlsl/common/ShaderOutputs.hlsl"
#include "hlsl/sky/SkyColor.hlsl"
#include "hlsl/sky/SkyParams.hlsl"
#include "hlsl/reflections/reflectionsCommon.hlsl"
#include "hlsl/water/waterCommon.hlsl"
#include "hlsl/voxels/anisoSeparate/VoxelRayTracingCommon.hlsl"

// Unified half res screen space reflections for front-most reflector, water (transparent) or reflective opaque surface

float4x4 ViewProjectionMatrix;
float4x4 InvViewProjectionMatrix;
float3 CameraPosition;
uint ResId; // unused, enables descriptor heap indexing used by sky textures

Texture2D<float4> SceneColor : register(t0);
Texture2D<float2> HiZ : register(t1); // full res pyramid, x = closest, y = farthest (reversed Z)
Texture2D<float4> SceneNormal : register(t2);
Texture2D<float4> TransparentColor : register(t3);
Texture2D<float2> TransparentNormal : register(t4);
Texture2D<float> TransparentDepth : register(t5);
Texture2D GiTexture : register(t6);

StructuredBuffer<SceneRenderingStateParams> SceneRenderingState : register(t7);

cbuffer SkyParamsBuffer : register(b1)
{
	SkyParams Sky;
}

cbuffer SceneVoxelInfo : register(b2)
{
	AnisoSeparateSceneVoxelCbufferIndexed VoxelInfo;
};

SamplerState LinearSampler : register(s0);
SamplerState LinearWrapSampler : register(s1);

static const uint HIZ_MAX_ITERATIONS = 128;
// Assumed object thickness as fraction of distance from camera, rays further behind the depth buffer pass behind objects
static const float SSR_RELATIVE_THICKNESS = 0.01f;
// Reversed Z is ~1/distance, so relative distance thickness becomes a depth ratio
static const float HIZ_THICKNESS_SCALE = 1.0f / (1.0f + SSR_RELATIVE_THICKNESS);
// Ray start offset along surface normal relative to camera distance, avoids self intersection
static const float RAY_NORMAL_OFFSET = 0.001f;
// Ray start skip in full res pixels
static const float RAY_START_PIXELS = 1.5f;

struct Reflector
{
	int2 texel;
	float depth;
	float3 normal;
	float roughness;
	float type;
};

struct TraceOutput
{
	float4 color : SV_Target0;
	float4 data : SV_Target1;
};

float borderBlend(float2 uv, float edgeThreshold)
{
	float minDist = min(min(uv.x, 1.0 - uv.x), min(uv.y, 1.0 - uv.y));
	float alpha = saturate(minDist / edgeThreshold);

	return 1 - pow(1 - alpha, 2);
}

// Approximate specular lobe cone (Phong equivalent of GGX) as used in cone traced reflections
float RoughnessToConeTan(float roughness)
{
	float alpha = roughness * roughness;
	float specularPower = 2.0f / max(alpha * alpha, 1e-6f) - 2.0f;
	float cosTheta = pow(0.244f, 1.0f / (specularPower + 1.0f));

	return sqrt(saturate(1 - cosTheta * cosTheta)) / cosTheta;
}

// Picks reflecting surface in the 2x2 full res block of this half res pixel, water (transparent in front) wins
bool FindReflector(int2 halfResPixel, int2 size, out Reflector r)
{
	r = (Reflector)0;

	const int2 offsets[4] = { int2(0, 0), int2(1, 0), int2(0, 1), int2(1, 1) };

	[unroll]
	for (int i = 0; i < 4; i++)
	{
		int2 texel = min(halfResPixel * 2 + offsets[i], size - 1);

		if (TransparentColor.Load(int3(texel, 0)).a > 0)
		{
			r.texel = texel;
			r.depth = TransparentDepth.Load(int3(texel, 0));
			r.normal = DecodeWaterNormal(TransparentNormal.Load(int3(texel, 0)));
			r.roughness = WaterFilteredRoughness(TransparentNormal, TransparentColor, texel, r.normal);
			r.type = REFLECTOR_WATER;
			return true;
		}
	}

	[unroll]
	for (int j = 0; j < 4; j++)
	{
		int2 texel = min(halfResPixel * 2 + offsets[j], size - 1);

		float4 normalData = SceneNormal.Load(int3(texel, 0));
		float reflectivity, roughness;
		DecodeSurfaceReflection(normalData.w, reflectivity, roughness);

		if (reflectivity > 0 && any(normalData.xyz != 0))
		{
			r.texel = texel;
			r.depth = HiZ.Load(int3(texel, 0)).x;
			r.normal = normalize(normalData.xyz);
			r.roughness = roughness;
			r.type = REFLECTOR_OPAQUE;
			return true;
		}
	}

	return false;
}

float3 ProjectToPixel(float4 clipPosition, float2 size)
{
	float3 ndc = clipPosition.xyz / clipPosition.w;
	return float3((ndc.x * 0.5f + 0.5f) * size.x, (0.5f - ndc.y * 0.5f) * size.y, ndc.z);
}

// Screen space ray in full res pixels + NDC depth, linear in t. tMax clips it to screen and depth range.
void BuildScreenRay(float3 worldStart, float3 worldDirection, float2 size, out float3 origin, out float3 direction, out float tMax)
{
	float4 clipStart = mul(float4(worldStart, 1), ViewProjectionMatrix);
	float4 clipDirection = mul(float4(worldDirection, 0), ViewProjectionMatrix);

	// Rays moving away end at their vanishing point, others are clipped before the near plane (clip z == w in reversed Z)
	float4 clipEnd = clipDirection;
	if (clipDirection.w <= 0.01f)
	{
		float rayLength = 1000.0f * clipStart.w;
		float nearPlaneRate = clipDirection.z - clipDirection.w;
		if (nearPlaneRate > 0)
			rayLength = min(rayLength, 0.999f * (clipStart.w - clipStart.z) / nearPlaneRate);

		clipEnd = clipStart + clipDirection * rayLength;
	}

	origin = ProjectToPixel(clipStart, size);
	direction = ProjectToPixel(clipEnd, size) - origin;

	tMax = 1;
	if (direction.x > 0)
		tMax = min(tMax, (size.x - origin.x) / direction.x);
	else if (direction.x < 0)
		tMax = min(tMax, -origin.x / direction.x);
	if (direction.y > 0)
		tMax = min(tMax, (size.y - origin.y) / direction.y);
	else if (direction.y < 0)
		tMax = min(tMax, -origin.y / direction.y);
	if (direction.z < 0)
		tMax = min(tMax, -origin.z / direction.z);
}

// Hierarchical traversal of min/max depth pyramid. Cells fully in front of closest depth or fully behind
// farthest depth (by more than thickness) are skipped, so rays can also pass behind thin foreground objects.
bool TraceHiZ(float3 origin, float3 direction, float tStart, float tMax, out float2 hitPixel, out float hitT)
{
	uint width, height, levels;
	HiZ.GetDimensions(0, width, height, levels);
	const int maxMip = int(levels) - 1;

	const float2 invDirection = float2(
		direction.x != 0 ? 1.0f / direction.x : 1e30f,
		direction.y != 0 ? 1.0f / direction.y : 1e30f);
	const float2 cellExitOffset = float2(direction.x >= 0 ? 1.0f : 0.0f, direction.y >= 0 ? 1.0f : 0.0f);
	const float2 boundaryNudge = float2(direction.x >= 0 ? 0.01f : -0.01f, direction.y >= 0 ? 0.01f : -0.01f);
	// Depth change per pixel along the ray, steep rays may pierce a surface between two samples
	const float depthStep = abs(direction.z) / max(max(abs(direction.x), abs(direction.y)), 1e-4f);

	float t = tStart;
	int mip = 0;
	hitPixel = 0;
	hitT = 0;

	[loop]
	for (uint i = 0; i < HIZ_MAX_ITERATIONS && t < tMax; i++)
	{
		const float3 position = origin + direction * t;
		const float cellSize = float(1u << uint(mip));
		const float2 cell = floor(position.xy / cellSize);

		const float2 tBoundary = ((cell + cellExitOffset) * cellSize + boundaryNudge - origin.xy) * invDirection;
		const float tExit = min(min(tBoundary.x, tBoundary.y), tMax);

		const int2 mipSize = int2(max(width >> uint(mip), 1u), max(height >> uint(mip), 1u));
		const float2 bounds = HiZ.Load(int3(min(int2(cell), mipSize - 1), mip));

		bool skip;
		if (mip == 0)
		{
			// Compare where the ray passes nearest to the texel center, where the depth was sampled
			float2 toCenter = cell + 0.5f - origin.xy;
			float tCenter = clamp(dot(toCenter, direction.xy) / max(dot(direction.xy, direction.xy), 1e-8f), t, tExit);
			float rayDepth = origin.z + direction.z * tCenter;

			skip = rayDepth > bounds.x || rayDepth < bounds.x * HIZ_THICKNESS_SCALE - depthStep;

			if (!skip)
			{
				hitT = tCenter;
				hitPixel = origin.xy + direction.xy * tCenter;
				return true;
			}
		}
		else
		{
			const float exitDepth = origin.z + direction.z * tExit;
			skip = min(position.z, exitDepth) > bounds.x || max(position.z, exitDepth) < bounds.y * HIZ_THICKNESS_SCALE - depthStep;
		}

		if (skip)
		{
			t = tExit;
			mip = min(mip + 1, maxMip);
		}
		else
			mip--;
	}

	return false;
}

TraceOutput PSMain(VS_OUTPUT input)
{
	TraceOutput output = (TraceOutput)0;

	uint width, height, levels;
	HiZ.GetDimensions(0, width, height, levels);
	const float2 size = float2(width, height);

	Reflector reflector;
	if (!FindReflector(int2(input.Position.xy), int2(width, height), reflector))
		return output;

	const bool isWater = reflector.type == REFLECTOR_WATER;

	float2 uv = (reflector.texel + 0.5f) / size;
	float3 worldPosition = ReconstructWorldPosition(uv, reflector.depth, InvViewProjectionMatrix);
	float viewDistance = length(worldPosition - CameraPosition);
	float3 cameraVector = (worldPosition - CameraPosition) / viewDistance;

	float3 reflectionVector = normalize(reflect(cameraVector, reflector.normal));

	float3 origin, direction;
	float tMax;
	float3 offsetNormal = reflector.normal;
	if (isWater && dot(cameraVector, offsetNormal) > 0)
		offsetNormal = -offsetNormal;
	BuildScreenRay(worldPosition + offsetNormal * (viewDistance * RAY_NORMAL_OFFSET), reflectionVector, size, origin, direction, tMax);

	float pixelsPerT = max(abs(direction.x), abs(direction.y));
	float tStart = min(RAY_START_PIXELS / max(pixelsPerT, 1e-4f), tMax);

	float2 hitPixel;
	float hitT;
	float4 reflection = 0;
	float rayT = tMax;

	if (TraceHiZ(origin, direction, tStart, tMax, hitPixel, hitT))
	{
		float2 hitUV = hitPixel / size;
		reflection = float4(SceneColor.SampleLevel(LinearSampler, hitUV, 0).rgb, borderBlend(hitUV, 0.2f));
		rayT = hitT;
	}

	float blurSigma = WATER_BLUR_SIGMA;

	// Reflection cone footprint grows with traced distance, screen length is used as its projected proxy.
	float rayLengthHalfRes = length(direction.xy * rayT) * 0.5f;
	float coneSigma = min(MAX_BLUR_SIGMA, 0.5f * rayLengthHalfRes * RoughnessToConeTan(reflector.roughness));
	blurSigma = isWater ? max(blurSigma, coneSigma) : coneSigma;

	if (reflection.a < 1)
	{
		// at extreme angles voxels return neighbour hit as ray glides close to ground/wall - adjust for (dot > 0.9)
		const float steepAngleWeight = pow(saturate(dot(cameraVector, reflectionVector)), 10);

		float4 voxelReflection = RayTraceCascades(worldPosition + reflectionVector * (1 + steepAngleWeight), reflectionVector, 0, VoxelInfo);
		voxelReflection.a *= 1 - steepAngleWeight;

		reflection.rgb = lerp(voxelReflection.rgb, reflection.rgb, reflection.a);
		reflection.a = max(reflection.a, voxelReflection.a);

		// voxels might be too rough so force some blur
		blurSigma = max(blurSigma, MAX_BLUR_SIGMA * 0.5f);
	}

	float3 skyColor = getSkyColor(reflectionVector, Sky, LinearWrapSampler) * saturate(reflectionVector.y * 3);
	if (isWater && SceneRenderingState[0].Underwater == 1.0f)
		skyColor = SceneRenderingState[0].WaterColor * Sky.SunColor;

	float skyObscurance = saturate(GiTexture.Load(int3(input.Position.xy, 0)).w - 0.9) * 10;

	reflection.rgb = lerp(skyColor, reflection.rgb, saturate(reflection.a + skyObscurance));

	output.color = reflection;
	output.data = float4(blurSigma, viewDistance, reflector.type, reflector.depth);

	return output;
}
