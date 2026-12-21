#pragma once

#include "FrameCompositor/Tasks/CompositorTask.h"

class SkyTask : public CompositorTask
{
public:

	SkyTask(RenderProvider provider, RenderWorld&);
	~SkyTask();

	void recordCommands(RenderContext& ctx, CommandsData& commands, CompositorPass& pass) override;

	Execution getExecution(CompositorPass&) const override;
	void resize(CompositorPass& pass) override;

private:

	void capture(RenderContext& ctx, ID3D12GraphicsCommandList* commandList, GpuTexture2D& target);

	CbufferView shadowParams;
	XMFLOAT4X4 captureMatrices[2]{};
	UINT currentCapture{};
	float elapsed{};
	bool hasCapture{};
	bool hasPreviousCapture{};
};
