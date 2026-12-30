#include "FrameCompositor/Tasks/ShadowsRenderTask.h"
#include "Scene/RenderObject.h"
#include "Scene/RenderWorld.h"

ShadowsRenderTask::ShadowsRenderTask(RenderProvider p, RenderWorld& w, ShadowMaps& shadows) : shadowMaps(shadows), CompositorTask(p, w)
{
	for (UINT i = 0; auto& cascade : cascades)
	{
		cascade.renderables = renderWorld.getRenderables(Order::Normal);
		cascade.filterFlag = RenderObjectFlag::NoShadowCascade0 << i;
		cascade.viewId = RenderViewId(RenderViewId_ShadowCascade0 + i);
		i++;
	}
}

ShadowsRenderTask::~ShadowsRenderTask()
{
	running = false;

	for (auto& shadow : cascades)
	{
		if (shadow.eventBegin)
		{
			SetEvent(shadow.eventBegin);
			shadow.worker.join();
			shadow.commands.deinit();
			CloseHandle(shadow.eventBegin);
			CloseHandle(shadow.eventFinish);
		}
	}
}

AsyncTasksInfo ShadowsRenderTask::buildAsyncTasks(CompositorPass&)
{
	depthQueue = renderWorld.createQueue({}, MaterialTechnique::DepthShadowmap);

	AsyncTasksInfo tasks;

	for (auto& shadow : cascades)
	{
		shadow.eventBegin = CreateEvent(NULL, FALSE, FALSE, NULL);
		shadow.eventFinish = CreateEvent(NULL, FALSE, FALSE, NULL);
		shadow.commands = provider.renderSystem.core.CreateCommandList(L"Shadows", PixColor::Shadows);

		shadow.worker = std::thread([this, idx = tasks.size()]
			{
				auto& shadow = cascades[idx];
				auto& cascade = shadowMaps.cascades[idx];

				while (WaitForSingleObject(shadow.eventBegin, INFINITE) == WAIT_OBJECT_0 && running)
				{
					prepareShadowCascade(shadow, cascade);

					SetEvent(shadow.eventFinish);
				}
			});

		tasks.emplace_back(shadow.eventFinish, shadow.commands);
	}

	return tasks;
}

void ShadowsRenderTask::update(RenderContext& renderCtx, CompositorPass&)
{
	ctx = renderCtx;

	for (auto& shadow : cascades)
	{
		SetEvent(shadow.eventBegin);
	}
}

void ShadowsRenderTask::prepareShadowCascade(ShadowWork& shadow, ShadowMaps::ShadowData& cascade)
{
	if (!cascade.update)
	{
		SetEvent(shadow.eventFinish);
		return;
	}

	auto marker = provider.renderSystem.core.StartCommandList(shadow.commands);

	auto& sceneInfo = shadow.renderablesData;

	shadow.renderables->createFilteredIds(shadow.filterFlag, shadow.idFilter);
	shadow.renderables->updateVisibility(cascade.camera, shadow.idFilter, sceneInfo);

	cascade.texture.PrepareAsDepthTarget(shadow.commands.commandList, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

	ShaderConstantsProvider constants(provider.params, sceneInfo, cascade.camera, *ctx.camera, cascade.texture);
	constants.viewId = shadow.viewId;
	depthQueue->renderObjects(constants, shadow.commands.commandList);

	cascade.texture.PrepareAsView(shadow.commands.commandList, D3D12_RESOURCE_STATE_DEPTH_WRITE);
}
