#pragma once

#include "FrameCompositor/Tasks/CompositorTask.h"
#include "Resources/Compute/ComputeShader.h"

class HiZDownsampleCS : public ComputeShader
{
public:

	struct
	{
		UINT ResIdSource{};
		UINT ResIdTarget{};
		XMUINT2 SourceSize{};
		XMUINT2 TargetSize{};
		UINT FirstPass{};
	}
	data;

	void dispatch(ID3D12GraphicsCommandList* commandList, UINT depthSrv, const std::vector<ShaderTextureViewUAV>& mips, GpuTexture2D& target);
};

// Builds a hierarchical depth pyramid (R32G32: closest, farthest reversed depth) with full mip chain.
// Usage: task HiZDepthDownsample (compute_shader) { in <depth> out <rwtexture R32G32_FLOAT mips> }
class HiZDownsampleTask : public CompositorTask
{
public:

	HiZDownsampleTask(RenderProvider provider, RenderWorld&);
	~HiZDownsampleTask();

	void initialize(CompositorPass& pass) override;
	void resize(CompositorPass& pass) override;
	void recordCommands(RenderContext& ctx, CommandsData& commands, CompositorPass& pass) override;

	Execution getExecution(CompositorPass&) const override { return { RecordMode::Inline, Queue::Graphics }; }

private:

	std::vector<ShaderTextureViewUAV> mipUavs;
	HiZDownsampleCS cs;
};
