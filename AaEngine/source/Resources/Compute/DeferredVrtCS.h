#pragma once

#include "Resources/Compute/ComputeShader.h"
#include "Utils/MathUtils.h"

class DeferredVrtGenerateRaysCS : public ComputeShader
{
public:
	struct DispatchParams
	{
		Matrix InvViewProjectionMatrix;
		Vector3 CameraPosition;
		UINT TexIdBlueNoise;
		XMUINT2 ViewportSize;
		UINT TexIdNormal;
		UINT TexIdDepth;
		UINT RayIndex;
		UINT RayCount;
		UINT OutputQueueIndex;
		UINT FrameCounter;
	};

	void dispatch(ID3D12GraphicsCommandList* commandList, const DispatchParams& params, ID3D12Resource* outputRays, ID3D12Resource* rayResults, ID3D12Resource* queueState, ID3D12Resource* dispatchArgs);
};

class DeferredVrtTraceRayCS : public ComputeShader
{
public:
	struct DispatchParams
	{
		Matrix InvViewProjectionMatrix;
		Vector3 CameraPosition;
		float Time;
		XMUINT2 ViewportSize;
		UINT CascadeIndex;
		UINT InputQueueIndex;
		UINT OutputQueueIndex;
		UINT IsLastCascade;
		UINT Padding0;
		UINT Padding1;
	};

	void dispatchIndirect(ID3D12GraphicsCommandList* commandList, ID3D12CommandSignature* commandSignature, const DispatchParams& params, D3D12_GPU_VIRTUAL_ADDRESS voxelInfo, ID3D12Resource* inputRays, ID3D12Resource* outputRays, ID3D12Resource* rayResults, ID3D12Resource* queueState, ID3D12Resource* outputDispatchArgs, ID3D12Resource* indirectDispatchArgs);
};

class DeferredVrtCoarseTraceRayCS : public ComputeShader
{
public:
	struct DispatchParams
	{
		Matrix InvViewProjectionMatrix;
		Vector3 CameraPosition;
		float Time;
		XMUINT2 ViewportSize;
		UINT CascadeIndex;
		UINT InputQueueIndex;
		UINT HitQueueIndex;
		UINT BypassQueueIndex;
		UINT IsLastCascade;
		UINT CoarseMip;
	};

	void dispatchIndirect(ID3D12GraphicsCommandList* commandList, ID3D12CommandSignature* commandSignature, const DispatchParams& params, D3D12_GPU_VIRTUAL_ADDRESS voxelInfo, ID3D12Resource* inputRays, ID3D12Resource* hitRays, ID3D12Resource* bypassRays, ID3D12Resource* rayResults, ID3D12Resource* queueState, ID3D12Resource* hitDispatchArgs, ID3D12Resource* bypassDispatchArgs, ID3D12Resource* indirectDispatchArgs);
};

class DeferredVrtCollectRaysCS : public ComputeShader
{
public:
	struct DispatchParams
	{
		XMUINT2 ViewportSize;
		UINT RayIndex;
		UINT FrameCounter;
	};

	void dispatch(ID3D12GraphicsCommandList* commandList, const DispatchParams& params, D3D12_GPU_VIRTUAL_ADDRESS skyInfo, ID3D12Resource* rayResults, ID3D12Resource* accumulatedResults, ID3D12Resource* reservoirs);
};

class DeferredVrtRestirTemporalCS : public ComputeShader
{
public:
	struct DispatchParams
	{
		Matrix InvViewProjectionMatrix;
		XMUINT2 ViewportSize;
		UINT TexIdNormal;
		UINT TexIdDepth;
		UINT TexIdMotion;
		UINT TexIdAge;
		UINT ResIdOutput;
		UINT RayCount;
		UINT FrameCounter;
		UINT HistoryValid;
		UINT TexIdDepthPrev;
		UINT TexIdNormalPrev;
	};

	void dispatch(ID3D12GraphicsCommandList* commandList, const DispatchParams& params, D3D12_GPU_VIRTUAL_ADDRESS voxelInfo, D3D12_GPU_VIRTUAL_ADDRESS skyInfo, D3D12_GPU_VIRTUAL_ADDRESS reprojectionInfo, ID3D12Resource* reservoirs, ID3D12Resource* prevReservoirs, ID3D12Resource* accumulatedResults);
};

class DeferredVrtRestirSpatialCS : public ComputeShader
{
public:
	struct DispatchParams
	{
		Matrix InvViewProjectionMatrix;
		XMUINT2 ViewportSize;
		UINT TexIdNormal;
		UINT TexIdDepth;
		UINT ResIdOutput;
		UINT RayCount;
		UINT FrameCounter;
		UINT Padding0;
	};

	void dispatch(ID3D12GraphicsCommandList* commandList, const DispatchParams& params, ID3D12Resource* reservoirs, ID3D12Resource* accumulatedResults);
};

class DeferredVrtResetAccumulationCS : public ComputeShader
{
public:
	struct DispatchParams
	{
		XMUINT2 ViewportSize;
		UINT Padding0;
		UINT Padding1;
	};

	void dispatch(ID3D12GraphicsCommandList* commandList, const DispatchParams& params, ID3D12Resource* accumulatedResults);
};

class DeferredVrtResetQueueCS : public ComputeShader
{
public:
	struct DispatchParams
	{
		UINT QueueIndex;
		UINT Padding0;
		UINT Padding1;
		UINT Padding2;
	};

	void dispatch(ID3D12GraphicsCommandList* commandList, UINT queueIndex, ID3D12Resource* queueState, ID3D12Resource* dispatchArgs);
};