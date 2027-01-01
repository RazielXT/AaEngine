#pragma once

#include "FrameCompositor/Tasks/CompositorTask.h"
#include "Resources/Compute/DeferredVrtCS.h"
#include "Resources/Shader/ShaderDataBuffers.h"

class DeferredVrtComputeTask : public CompositorTask
{
public:
	DeferredVrtComputeTask(RenderProvider provider, RenderWorld& renderWorld);

	void initialize(CompositorPass& pass) override;
	void resize(CompositorPass& pass) override;
	void recordCommands(RenderContext& ctx, CommandsData& commands, CompositorPass& pass) override;

	Execution getExecution(CompositorPass&) const override { return { RecordMode::Inline, Queue::Graphics }; }

	static void setRayCount(UINT count);
	static UINT getRayCount();

private:
	struct RayData
	{
		UINT packedData;
		UINT packedNormal;
		float depth;
		float tCurrent;
		UINT packedDirection;
	};

	struct RayResult
	{
		UINT packedRadianceInfo[2];
		float hitT;
		UINT packedDirection;
	};

	struct AccumulatedResult
	{
		Vector4 radianceOcclusion;
	};

	struct Reservoir
	{
		Vector3 samplePos;
		UINT sampleInfo;
		UINT packedRadiance[2];
		float W;
		float M;
	};

	DeferredVrtResetQueueCS resetQueueCS;
	DeferredVrtGenerateRaysCS generateRaysCS;
	DeferredVrtCoarseTraceRayCS coarseTraceRayCS;
	DeferredVrtTraceRayCS traceRayCS;
	DeferredVrtCollectRaysCS collectRaysCS;
	DeferredVrtRestirTemporalCS restirTemporalCS;
	DeferredVrtRestirSpatialCS restirSpatialCS;

	ComPtr<ID3D12Resource> rayQueues[3];
	ComPtr<ID3D12Resource> queueState;
	ComPtr<ID3D12Resource> dispatchArgs[3];
	ComPtr<ID3D12Resource> rayResults;
	ComPtr<ID3D12Resource> accumulatedResults;
	ComPtr<ID3D12Resource> reservoirs[2];
	ComPtr<ID3D12CommandSignature> dispatchCommandSignature;

	CbufferView sceneVoxelInfo;
	TextureStatePair normal;
	TextureStatePair depth;
	TextureStatePair motion;
	TextureStatePair age;
	TextureStatePair depthPrev;
	TextureStatePair normalPrev;
	TextureStatePair output;
	UINT pixelCount = 0;
	UINT rayCount = 0;
	UINT maxRays = 0;
	UINT blueNoiseTexId = 0;
	UINT reservoirIndex = 0;
	bool reservoirHistoryValid = false;
	bool buffersNeedInitialTransition = false;
	bool rayBuffersNeedInitialTransition = false;

	void loadBlueNoise();
	void initializeResources(CompositorPass& pass);
	void createRayBuffers(UINT count);
	void createDispatchCommandSignature();
	void transitionBuffer(ID3D12GraphicsCommandList* commandList, ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after);
	void uavBarrier(ID3D12GraphicsCommandList* commandList, ID3D12Resource* resource);
};