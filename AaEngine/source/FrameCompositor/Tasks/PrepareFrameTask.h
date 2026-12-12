#pragma once

#include "FrameCompositor/Tasks/CompositorTask.h"
#include "Resources/Shader/ShaderDataBuffers.h"

class ShadowMaps;

class PrepareFrameTask : public CompositorTask
{
public:

	PrepareFrameTask(RenderProvider provider, RenderWorld&, ShadowMaps& shadows);
	~PrepareFrameTask();

	void recordCommands(RenderContext& ctx, CommandsData& commands, CompositorPass& pass) override;

	Execution getExecution(CompositorPass&) const override;

private:

	void prepareMotionVectors(RenderContext& ctx);
	void prepareVgiReprojection(RenderContext& ctx);

	// Matches VgiReprojectionParams in deferredVRT_reprojectCommon.hlsl
	struct VgiReprojectionData
	{
		XMFLOAT4X4 InvViewProjection;
		XMFLOAT4X4 PrevViewProjection;
		XMFLOAT4X4 PrevInvViewProjection;
		XMFLOAT3 CameraPosition;
		float Padding0;
		XMFLOAT2 JitterDelta;
		XMFLOAT2 Padding1;
	};
	CbufferView vgiReprojectionBuffer;
	XMFLOAT4X4 prevViewProjection{};
	bool hasPrevViewProjection = false;

	ShadowMaps& shadowMaps;
};
