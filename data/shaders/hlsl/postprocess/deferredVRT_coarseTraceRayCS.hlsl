#include "deferredVRT_computeCommon.hlsl"

cbuffer CB0 : register(b0)
{
	float4x4 InvViewProjectionMatrix;
	float3 CameraPosition;
	float Time;
	uint2 ViewportSize;
	uint CascadeIndex;
	uint InputQueueIndex;
	uint HitQueueIndex;
	uint BypassQueueIndex;
	uint IsLastCascade;
	uint CoarseMip;
	uint RayCount;
	uint Padding0;
	uint Padding1;
	uint Padding2;
};

cbuffer SceneVoxelInfo : register(b1)
{
	AnisoSeparateSceneVoxelCbufferIndexed VoxelInfo;
};

StructuredBuffer<DeferredVrtRayData> InputRays : register(t0);

RWStructuredBuffer<DeferredVrtRayData> HitRays : register(u0);
RWStructuredBuffer<DeferredVrtRayData> BypassRays : register(u1);
RWStructuredBuffer<DeferredVrtRayResult> RayResults : register(u2);
RWStructuredBuffer<uint> QueueState : register(u3);
RWStructuredBuffer<uint> HitDispatchArgs : register(u4);
RWStructuredBuffer<uint> BypassDispatchArgs : register(u5);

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

	bool enqueueHit = false;
	bool enqueueBypass = false;

	if (any(localUV < 0.0f) || any(localUV > 1.0f))
	{
		enqueueBypass = !IsLastCascade;
	}
	else
	{
		RayTraceResult traceResult = RayTraceSingle(currentStart, rayDirection, CoarseMip, cascade);
		ray.tCurrent = max(ray.tCurrent, length(traceResult.exitWorldPos - baseRayStart));

		enqueueHit = traceResult.hit;
		enqueueBypass = !traceResult.hit && !IsLastCascade;
	}

	if (!enqueueHit && !enqueueBypass)
		RayResults[resultIndex] = DeferredVrtMissResult(ray.packedDirection);

	// Both appends are reached by every remaining lane (wave-level atomics)
	DeferredVrtAppendRay(HitRays, QueueState, HitQueueIndex, HitDispatchArgs, enqueueHit, ray);
	DeferredVrtAppendRay(BypassRays, QueueState, BypassQueueIndex, BypassDispatchArgs, enqueueBypass, ray);
}
