//#include "hlsl/voxels/anisoSeparate/VoxelConeTracingCommon.hlsl"
#include "hlsl/postprocess/WorldReconstruction.hlsl"
#include "hlsl/postprocess/PostProcessCommon.hlsl"
#include "hlsl/common/ResourceAccess.hlsl"
#include "hlsl/common/Random.hlsl"
#include "hlsl/common/BlueNoise.hlsl"
#include "hlsl/common/SceneRenderingState.hlsl"
#include "hlsl/sky/SkyColor.hlsl"
#include "hlsl/sky/SkyParams.hlsl"

float4x4 WorldMatrix;
float4x4 ViewProjectionMatrix;
float4x4 InvViewProjectionMatrix;

float3 CameraPosition;
float Time;
uint TexIdSceneColor;
uint TexIdSceneDepthHigh;
uint TexIdWaterColor;
uint TexIdWaterNormal;
uint TexIdWaterDepth;

StructuredBuffer<SceneRenderingStateParams> SceneRenderingState : register(t0);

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
SamplerState LinearBorderSampler : register(s3);

static const int NUM_RAY_MARCH_SAMPLES = 64;
static const float MAX_REFLECTION_RAY_MARCH_STEP = (1.0f / (NUM_RAY_MARCH_SAMPLES + 1));
static const int NUM_BINARY_SEARCH_SAMPLES = 8;
// Assumed object thickness as fraction of distance from camera, rays further behind the depth buffer pass behind objects
static const float SSR_RELATIVE_THICKNESS = 0.01f;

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

	return 1 - pow(1 - alpha, 2);
}


float4 GetReflection(
	float3 ScreenSpaceReflectionVec, 
	float3 ScreenSpacePos,
	float3 reflection)
{
	Texture2D DepthBufferHigh = GetTexture2D(TexIdSceneDepthHigh);
	float3 PrevRaySample = ScreenSpacePos;
	bool PrevBehind = false;

	// Raymarch in the direction of the ScreenSpaceReflectionVec until you get an intersection with your z buffer
	for (int RayStepIdx = 1; RayStepIdx < NUM_RAY_MARCH_SAMPLES; RayStepIdx++)
	{
		float w = lerp(0.5f, 1.5f, RayStepIdx * MAX_REFLECTION_RAY_MARCH_STEP);
		float3 RaySample = w * (RayStepIdx * MAX_REFLECTION_RAY_MARCH_STEP) * ScreenSpaceReflectionVec + ScreenSpacePos;

		if (RaySample.x < 0 || RaySample.y < 0 || RaySample.x > 1 || RaySample.y > 1 || RaySample.z <= 0)
			break;

		float ZBufferVal = DepthBufferHigh.Sample(DepthSampler, RaySample.xy).r;
		bool Behind = RaySample.z < ZBufferVal; // reversed Z

		if (Behind)
		{
			float3 MinRaySample = PrevBehind ? RaySample : PrevRaySample; // in front of scene when just crossed
			float3 MaxRaySample = RaySample;     // behind scene

			// Refine only when ray just crossed the depth buffer, otherwise it's already marching behind something
			if (!PrevBehind)
			{
				for (int i = 0; i < NUM_BINARY_SEARCH_SAMPLES; i++)
				{
					float3 MidRaySample = lerp(MinRaySample, MaxRaySample, 0.5);
					float MidZ = DepthBufferHigh.Sample(DepthSampler, MidRaySample.xy).r;

					if (MidRaySample.z > MidZ)
						MinRaySample = MidRaySample;
					else
						MaxRaySample = MidRaySample;
				}
			}

			// Always evaluate on the "behind" side so depth and color come from the same surface
			float3 Hit = MaxRaySample;
			float HitSceneZ = DepthBufferHigh.Sample(DepthSampler, Hit.xy).r;

			// Thickness test in world units, raw reversed depth is too non-linear for this
			float3 SceneWorld = ReconstructWorldPosition(Hit.xy, HitSceneZ, InvViewProjectionMatrix);
			float3 RayWorld = ReconstructWorldPosition(Hit.xy, Hit.z, InvViewProjectionMatrix);
			float SceneDist = distance(SceneWorld, CameraPosition);
			float BehindDist = distance(RayWorld, CameraPosition) - SceneDist;

			float3 BracketStart = ReconstructWorldPosition(MinRaySample.xy, MinRaySample.z, InvViewProjectionMatrix);
			float Thickness = distance(BracketStart, RayWorld) + SceneDist * SSR_RELATIVE_THICKNESS;

			if (HitSceneZ > 0 && BehindDist < Thickness)
			{
				float alpha = borderBlend(Hit.xy, 0.05f);
				return float4(GetTexture2D(TexIdSceneColor).Sample(LinearBorderSampler, Hit.xy).rgb, alpha);
			}
			// else: ray passes behind an object in front, keep marching
		}

		PrevBehind = Behind;
		PrevRaySample = RaySample;
	}

	return 0.xxxx;
}

float2 getJitter(float2 uv, float jitterAmount)
{
	float2 jitterOffset;
	jitterOffset.x = RandomFrom2DTime(uv + 0.5, Time) * 2.0 - 1.0;
	jitterOffset.y = RandomFrom2DTime(uv + 1.5, Time) * 2.0 - 1.0;
	return jitterOffset * jitterAmount;
}

float4 PSMain(VS_OUTPUT input) : SV_TARGET
{
	const float2 ScreenUV = input.TexCoord;

	Texture2D WaterBuffer = GetTexture2D(TexIdWaterColor);
	if (WaterBuffer.Sample(LinearWrapSampler, ScreenUV).a == 0)
		return float4(0,0,0,0);

	Texture2D DepthBuffer = GetTexture2D(TexIdWaterDepth);
	float worldZ = DepthBuffer.Sample(DepthSampler, ScreenUV).r;
	float3 WorldPosition = ReconstructWorldPosition(ScreenUV, worldZ, InvViewProjectionMatrix);

	float3 cameraVector = normalize(WorldPosition - CameraPosition);

	float3 normal = GetTexture2D(TexIdWaterNormal).Sample(LinearWrapSampler,ScreenUV).rgb; 

	float4 ScreenSpacePos = float4(ScreenUV, worldZ, 1.f);
	float3 ReflectionVector = reflect(cameraVector, normal.xyz);
	//ReflectionVector.xy += getJitter(ScreenUV, 0.01);
	//ReflectionVector.xy += (BlueNoise2D(input.Position.xy * 2) * 2 - 1) * 0.1f;

	if (SceneRenderingState[0].Underwater == 1.0f)
		ReflectionVector.y *= -1;

	float4 PointAlongReflectionVec = float4(ReflectionVector + WorldPosition, 1.f);
	float4 ScreenSpaceReflectionPoint = mul(PointAlongReflectionVec, ViewProjectionMatrix);
	ScreenSpaceReflectionPoint /= ScreenSpaceReflectionPoint.w;
	ScreenSpaceReflectionPoint.xy = ScreenSpaceReflectionPoint.xy * float2(0.5, -0.5) + float2(0.5, 0.5);
	
	// Compute the sreen space reflection vector as the difference of the two screen space points
	float3 ScreenSpaceReflectionVec = normalize(ScreenSpaceReflectionPoint.xyz - ScreenSpacePos.xyz);

	float4 reflection = GetReflection(ScreenSpaceReflectionVec, ScreenSpacePos.xyz, -ReflectionVector);

	reflection.rgb = lerp(getSkyColor(-cameraVector, Sky, LinearWrapSampler), reflection.rgb, reflection.a);

	/*if (false && reflection.a == 0)
	{
		float3 jjj = getJitter(ScreenUV, 0.5).xyx;
		SceneVoxelChunkInfo Voxels = VoxelInfo.FarVoxels;
		Texture3D voxelmap = ResourceDescriptorHeap[Voxels.TexId];

		float3 rayDir = ReflectionVector;
		float stepSize = 6.f; // Adjust as needed
		float3 rayStart = WorldPosition + rayDir * 3 * stepSize;

		float4 nearVoxel = 0.xxxx;
		for (int i = 1; i < 64; ++i)
		{
			// Move the ray position
			float3 rayPos = rayStart + rayDir * stepSize * i;
			stepSize += 1 / 16.f;

			// Convert to UVW coordinates (range [0, 1])
			float3 voxelUV = (rayPos - Voxels.Offset) / Voxels.WorldSize;

			if (voxelUV.x <= 0 || voxelUV.x >= 1 || voxelUV.y <= 0 || voxelUV.y >= 1 || voxelUV.z <= 0 || voxelUV.z >= 1)
			{
				nearVoxel.a = 0;
				break;
			}

			// Sample the 3D texture
			nearVoxel = voxelmap.SampleLevel(PointSampler, voxelUV, 2);

			// If a filled voxel is hit
			if (nearVoxel.a > 0.f)
			{		
				float detailStepSize = stepSize / 4.f; // Adjust as needed

				for (int i = 4; i >= 0; i--)
				{
					float3 rayPosDetail = rayPos - rayDir * i * detailStepSize + jjj;
					float3 voxelUV = (rayPosDetail - Voxels.Offset) / Voxels.WorldSize;
					nearVoxel = voxelmap.SampleLevel(PointSampler, voxelUV, 0);
					
					if (nearVoxel.a > 0.f)
						break;
				}
			}

			// If a filled voxel is hit
			if (nearVoxel.a > 0.f)
				break;
		}

		if (nearVoxel.a != 0.f)	
			reflection = float4(nearVoxel.rgb , 1);
	}*/

	return reflection;
}
