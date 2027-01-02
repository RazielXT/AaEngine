#include "FrameCompositor/Tasks/PrepareFrameTask.h"
#include "Scene/RenderWorld.h"
#include "Scene/Camera.h"
#include "RenderCore/ShadowMaps.h"
#include "RenderObject/Grass/Grass.h"
#include "RenderObject/Terrain/ProgressiveTerrain.h"
#include "RenderObject/Vegetation/Vegetation.h"
#include "Scene/EntityInstancing.h"
#include "RenderCore/Voxels/anisoSeparate/AnisoSeparateVoxelization.h"

PrepareFrameTask::PrepareFrameTask(RenderProvider provider, RenderWorld& w, ShadowMaps& shadows) : shadowMaps(shadows), CompositorTask(provider, w)
{
	vgiReprojectionBuffer = provider.resources.shaderBuffers.CreateCbufferResource(sizeof(VgiReprojectionData), "VgiReprojection");
}

PrepareFrameTask::~PrepareFrameTask()
{
}

void PrepareFrameTask::recordCommands(RenderContext& ctx, CommandsData& cmd, CompositorPass& pass)
{
	auto* terrain = provider.services.get<ProgressiveTerrain>();
	auto* grass = provider.services.get<Grass>();
	auto* vegetation = provider.services.get<Vegetation>();
	auto* instancing = provider.services.get<InstancingManager>();

	if (pass.info.entry == "PostCompute")
	{
		if (!terrain)
			return;

		UINT viewIndex = 0;
		if (grass)
			grass->updateCulling(cmd.commandList, *ctx.camera, *ctx.camera, *terrain, viewIndex++);

		for (UINT i = 0; grass && i < 2; i++)
		{
			auto& cascade = shadowMaps.cascades[i];
			if (cascade.update)
				grass->updateCulling(cmd.commandList, cascade.camera, *ctx.camera, *terrain, viewIndex++);
		}
		return;
	}

	if (pass.info.entry == "Finish")
	{
		if (terrain)
			terrain->updateFinish();
		return;
	}

	auto& dlss = provider.renderSystem.upscale.dlss;
	if (dlss.enabled())
		ctx.camera->setPixelOffset(dlss.getJitter(), dlss.getRenderSize());
	auto& fsr = provider.renderSystem.upscale.fsr;
	if (fsr.enabled())
		ctx.camera->setPixelOffset(fsr.getJitter(), fsr.getRenderSize());
	if (!dlss.enabled() && !fsr.enabled())
		ctx.camera->clearPixelOffset();

	if (terrain)
	{
		terrain->update(cmd.commandList, *ctx.camera, shadowMaps, provider.params.frameIndex);
		if (instancing)
			instancing->updateHeightmap(cmd.commandList, ctx.camera->getPosition(), *terrain);
		if (vegetation)
		{
			vegetation->update(cmd.commandList, ctx.camera->getPosition(), *terrain);
			vegetation->notifyPlacementConsumers(cmd.commandList, *terrain);
			vegetation->updateCulling(cmd.commandList, *ctx.camera, *ctx.camera, *terrain);
			for (UINT i = 0; i < _countof(shadowMaps.cascades); ++i)
				if (shadowMaps.cascades[i].update)
					vegetation->updateCulling(cmd.commandList, shadowMaps.cascades[i].camera, *ctx.camera, *terrain, i + 1);
			constexpr float voxelExtent = AnisoSeparateVoxelization::CascadeExtends[AnisoSeparateVoxelization::CascadesCount - 1];
			ShadowMap voxelShadow;
			voxelShadow.texture.width = 256;
			shadowMaps.updateShadowMap(voxelShadow, ctx.camera->getPosition(), voxelExtent * 1.5f);
			// The voxel centers are snapped; include one outer-cascade texel around the camera-centered box.
			vegetation->updateCulling(cmd.commandList, voxelShadow.camera, *ctx.camera, *terrain,
				Vegetation::VoxelizationView, voxelExtent + voxelExtent * 2 / AnisoSeparateVoxelCascade::VoxelSize);
		}
		if (grass)
			grass->update(cmd.commandList, *ctx.camera, *terrain);
	}

	prepareMotionVectors(ctx);
}

CompositorTask::Execution PrepareFrameTask::getExecution(CompositorPass& pass) const
{
	if (pass.info.entry == "PostCompute")
		return { RecordMode::Inline, Queue::Compute };

	return { RecordMode::Inline, Queue::Graphics };
}

void PrepareFrameTask::prepareMotionVectors(RenderContext& ctx)
{
	// Assuming view and viewPrevious are pointers to View instances
	XMMATRIX viewMatrixCurrent = ctx.camera->getViewMatrix();
	static XMMATRIX viewMatrixPrevious = viewMatrixCurrent;
	XMMATRIX projMatrixCurrent = ctx.camera->getProjectionMatrixNoOffset();
	static XMMATRIX projMatrixPrevious = projMatrixCurrent;

	// Calculate the view reprojection matrix
	XMMATRIX viewReprojectionMatrix = XMMatrixMultiply(XMMatrixInverse(nullptr, viewMatrixCurrent), viewMatrixPrevious);

	// Calculate the reprojection matrix for TAA
	XMMATRIX reprojectionMatrix = XMMatrixMultiply(XMMatrixMultiply(XMMatrixInverse(nullptr, projMatrixCurrent), viewReprojectionMatrix), projMatrixPrevious);

	// Reflection history is stored in jittered screen space, so its reprojection must include jitter of both frames
	XMMATRIX projMatrixJitteredCurrent = ctx.camera->getProjectionMatrix();
	static XMMATRIX projMatrixJitteredPrevious = projMatrixJitteredCurrent;
	XMMATRIX jitteredReprojectionMatrix = XMMatrixMultiply(XMMatrixMultiply(XMMatrixInverse(nullptr, projMatrixJitteredCurrent), viewReprojectionMatrix), projMatrixJitteredPrevious);

	viewMatrixPrevious = viewMatrixCurrent;
	projMatrixPrevious = projMatrixCurrent;
	projMatrixJitteredPrevious = projMatrixJitteredCurrent;

	XMFLOAT4X4 reprojectionData;
	XMStoreFloat4x4((DirectX::XMFLOAT4X4*)&reprojectionData, XMMatrixTranspose(reprojectionMatrix));
	provider.resources.materials.getMaterial("MotionVectors")->SetParameter("ReprojectionMatrix", &reprojectionData._11, 16);

	XMStoreFloat4x4((DirectX::XMFLOAT4X4*)&reprojectionData, XMMatrixTranspose(jitteredReprojectionMatrix));
	provider.resources.materials.getMaterial("AccumulateReflections")->SetParameter("ReprojectionMatrix", &reprojectionData._11, 16);

	prepareVgiReprojection(ctx);
}

void PrepareFrameTask::prepareVgiReprojection(RenderContext& ctx)
{
	// Same jittered view-projection the scene (and so the depth buffer) is rendered with
	XMMATRIX viewProjection = XMMatrixMultiply(ctx.camera->getViewMatrix(), ctx.camera->getProjectionMatrix());
	XMMATRIX prev = hasPrevViewProjection ? XMLoadFloat4x4(&prevViewProjection) : viewProjection;

	VgiReprojectionData data{};
	XMStoreFloat4x4(&data.InvViewProjection, XMMatrixTranspose(XMMatrixInverse(nullptr, viewProjection)));
	XMStoreFloat4x4(&data.PrevViewProjection, XMMatrixTranspose(prev));
	XMStoreFloat4x4(&data.PrevInvViewProjection, XMMatrixTranspose(XMMatrixInverse(nullptr, prev)));
	data.CameraPosition = ctx.camera->getPosition();
	data.JitterDelta = ctx.camera->getJitterDelta();

	memcpy(vgiReprojectionBuffer.data[provider.params.frameIndex]->Memory(), &data, sizeof(data));

	XMStoreFloat4x4(&prevViewProjection, viewProjection);
	hasPrevViewProjection = true;
}
