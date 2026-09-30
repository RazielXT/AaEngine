#include "FrameCompositor/Tasks/WaterSimTask.h"
#include "Scene/RenderWorld.h"
#include "Scene/Camera.h"
#include "RenderObject/WaterSim/WaterSim.h"

WaterSimTask::WaterSimTask(RenderProvider provider, RenderWorld& w) : CompositorTask(provider, w)
{
}

WaterSimTask::~WaterSimTask()
{
}

void WaterSimTask::recordCommands(RenderContext& ctx, CommandsData& commands, CompositorPass& pass)
{
	auto* water = provider.services.get<WaterSim>();
	if (!water)
		return;

	if (pass.info.entry == "Compute")
		water->updateCompute(provider.renderSystem, commands.commandList, provider.params.timeDelta, provider.params.frameIndex);
	else
		water->update(provider.renderSystem, commands.commandList, provider.params.timeDelta, provider.params.frameIndex, ctx.camera->getPosition());
}

CompositorTask::Execution WaterSimTask::getExecution(CompositorPass& pass) const
{
	if (pass.info.entry == "Compute")
		return { RecordMode::Inline, Queue::Compute };

	// PrepareFrame
	return { RecordMode::Inline, Queue::Graphics };
}
