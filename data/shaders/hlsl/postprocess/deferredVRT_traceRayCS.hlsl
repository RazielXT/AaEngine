#include "deferredVRT_computeCommon.hlsl"

cbuffer CB0 : register(b0)
{
	float4x4 InvViewProjectionMatrix;
	float3 CameraPosition;
	float Time;
	uint2 ViewportSize;
	uint CascadeIndex;
	uint InputQueueIndex;
	uint OutputQueueIndex;
	uint IsLastCascade;
	uint RayCount;
	uint Padding0;
};

cbuffer SceneVoxelInfo : register(b1)
{
	AnisoSeparateSceneVoxelCbufferIndexed VoxelInfo;
};

StructuredBuffer<DeferredVrtRayData> InputRays : register(t0);

RWStructuredBuffer<DeferredVrtRayData> OutputRays : register(u0);
RWStructuredBuffer<DeferredVrtRayResult> RayResults : register(u1);
RWStructuredBuffer<uint> QueueState : register(u2);
RWStructuredBuffer<uint> DispatchArgs : register(u3);

[numthreads(DEFERRED_VRT_TRACE_THREADS, 1, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
	uint inputCount = QueueState[InputQueueIndex];
	uint queueIndex = DTid.x;
	if (queueIndex >= inputCount)
		return;

	DeferredVrtRayData ray = InputRays[queueIndex];
	uint2 pixel = UnpackPixel(ray.packedData);
	uint resultIndex = PixelIndex(pixel, ViewportSize) * RayCount + UnpackRayIndex(ray.packedData);
	float3 rayDirection = UnpackDirection(ray.packedDirection);

	float3 worldNormal = UnpackR11G10B11_SNORM(ray.packedNormal);
	float3 baseRayStart = ReconstructDeferredVrtWorldPosition(pixel, ViewportSize, ray.depth, InvViewProjectionMatrix) + worldNormal;

	float3 currentStart = baseRayStart + rayDirection * ray.tCurrent;

	AnisoSeparateSceneVoxelChunkInfo cascade = VoxelInfo.Voxels[CascadeIndex];
	float3 localUV = (currentStart - cascade.Offset) / cascade.WorldSize;

	if (any(localUV < 0.0f) || any(localUV > 1.0f))
	{
		if (IsLastCascade)
		{
			RayResults[resultIndex] = DeferredVrtMissResult(ray.packedDirection);
			return;
		}
		// Not inside this cascade, stream to the next one unchanged
	}
	else
	{
		if (CascadeIndex == 0)
			currentStart += rayDirection * 0.3f;
		else
			currentStart -= rayDirection * 0.3f;

		RayTraceResult traceResult = RayTraceSingle(currentStart, rayDirection, 0, cascade);

		if (traceResult.hit)
		{
			Texture3D<float4> facePosX = GetTexture3D(GetFaceTexId(cascade, 0));
			Texture3D<float4> faceNegX = GetTexture3D(GetFaceTexId(cascade, 1));
			Texture3D<float4> facePosY = GetTexture3D(GetFaceTexId(cascade, 2));
			Texture3D<float4> faceNegY = GetTexture3D(GetFaceTexId(cascade, 3));
			Texture3D<float4> facePosZ = GetTexture3D(GetFaceTexId(cascade, 4));
			Texture3D<float4> faceNegZ = GetTexture3D(GetFaceTexId(cascade, 5));

			int4 loadCoord = int4(traceResult.hitVoxelCoord, 0);
			float3 blendedColor = SampleAnisotropicColor(
				loadCoord, rayDirection,
				facePosX, faceNegX, facePosY, faceNegY, facePosZ, faceNegZ,
				traceResult.hitAxis);

			float hitT = dot(traceResult.exitWorldPos - baseRayStart, rayDirection);
			RayResults[resultIndex] = DeferredVrtHitResult(blendedColor, hitT, ray.packedDirection, CascadeIndex, DeferredVrtHitFace(traceResult.hitAxis, rayDirection));
			return;
		}

		if (IsLastCascade)
		{
			RayResults[resultIndex] = DeferredVrtMissResult(ray.packedDirection);
			return;
		}

		ray.tCurrent = dot(traceResult.exitWorldPos - baseRayStart, rayDirection);
	}

	// Everyone left needs to continue in the next cascade
	DeferredVrtAppendRay(OutputRays, QueueState, OutputQueueIndex, DispatchArgs, true, ray);
}
