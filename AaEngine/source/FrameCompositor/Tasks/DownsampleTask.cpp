#include "FrameCompositor/Tasks/DownsampleTask.h"
#include "Resources/DescriptorManager.h"

HiZDownsampleTask::HiZDownsampleTask(RenderProvider provider, RenderWorld& w) : CompositorTask(provider, w)
{
}

HiZDownsampleTask::~HiZDownsampleTask()
{
	DescriptorManager::get().removeUAV(mipUavs);
}

void HiZDownsampleTask::initialize(CompositorPass& pass)
{
	auto shader = provider.resources.shaders.getShader("HiZDownsampleCS", ShaderType::Compute, ShaderRef{ "postprocess/HiZDownsampleCS.hlsl", "main", "cs_6_6" });

	cs.init(*provider.renderSystem.core.device, *shader);
}

void HiZDownsampleTask::resize(CompositorPass& pass)
{
	auto& descriptors = DescriptorManager::get();

	descriptors.removeUAV(mipUavs);
	mipUavs = descriptors.createUAVMips(*pass.targets[0].texture);
}

void HiZDownsampleTask::recordCommands(RenderContext& ctx, CommandsData& commands, CompositorPass& pass)
{
	CommandsMarker marker(commands.commandList, "HiZDownsample", PixColor::Compositor2);

	TextureTransitions<2> tr;
	tr.add(pass.inputs[0]);
	tr.add(pass.targets[0]);
	tr.push(commands.commandList);

	cs.dispatch(commands.commandList, pass.inputs[0].texture->view.srvHeapIndex, mipUavs, *pass.targets[0].texture);
}

void HiZDownsampleCS::dispatch(ID3D12GraphicsCommandList* commandList, UINT depthSrv, const std::vector<ShaderTextureViewUAV>& mips, GpuTexture2D& target)
{
	commandList->SetPipelineState(pipelineState.Get());
	commandList->SetComputeRootSignature(signature);

	XMUINT2 sourceSize = { target.width, target.height };

	for (UINT mip = 0; mip < mips.size(); mip++)
	{
		XMUINT2 targetSize = { std::max(target.width >> mip, 1u), std::max(target.height >> mip, 1u) };

		data.ResIdSource = mip == 0 ? depthSrv : mips[mip - 1].heapIndex;
		data.ResIdTarget = mips[mip].heapIndex;
		data.SourceSize = sourceSize;
		data.TargetSize = targetSize;
		data.FirstPass = mip == 0;

		commandList->SetComputeRoot32BitConstants(0, sizeof(data) / sizeof(UINT), &data, 0);
		commandList->Dispatch((targetSize.x + 7) / 8, (targetSize.y + 7) / 8, 1);

		auto barrier = CD3DX12_RESOURCE_BARRIER::UAV(target.texture.Get());
		commandList->ResourceBarrier(1, &barrier);

		sourceSize = targetSize;
	}
}
