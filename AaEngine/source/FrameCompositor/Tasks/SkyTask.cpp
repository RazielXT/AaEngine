#include "FrameCompositor/Tasks/SkyTask.h"
#include "Scene/RenderWorld.h"
#include "Scene/Camera.h"
#include "RenderObject/Sky/SkyRendering.h"
#include <algorithm>

namespace
{
	constexpr float CaptureInterval = 0.5f;

	struct CloudShadowParameters
	{
		XMFLOAT4X4 Matrix;
		UINT TexId{};
		float Enabled{};
		float Padding[2]{};
	};
}

SkyTask::SkyTask(RenderProvider provider, RenderWorld& w) : CompositorTask(provider, w)
{
	shadowParams = provider.resources.shaderBuffers.CreateCbufferResource(sizeof(CloudShadowParameters), "CloudShadowParamsBuffer");
}

SkyTask::~SkyTask()
{
}

void SkyTask::recordCommands(RenderContext& ctx, CommandsData& cmd, CompositorPass& pass)
{
	auto* commandList = cmd.commandList;
	CommandsMarker marker(commandList, "CloudShadows", PixColor::DodgerBlue);

	GpuTextureStates::Transition(commandList, pass.targets);
	auto& coverage = *pass.targets[2].texture;
	coverage.PrepareAsRenderTarget(commandList, D3D12_RESOURCE_STATE_RENDER_TARGET, true);

	CloudShadowParameters params{};
	params.TexId = coverage.view.srvHeapIndex;
	auto* sky = provider.services.get<SkyRendering>();
	if (sky && sky->getClouds() && provider.params.sky.SunDirection.y < -0.01f)
	{
		UINT previousCapture = hasPreviousCapture ? 1 - currentCapture : currentCapture;
		if (!hasCapture)
		{
			currentCapture = 0;
			for (UINT i = 0; i < 2; ++i)
				pass.targets[i].texture->PrepareAsRenderTarget(commandList, D3D12_RESOURCE_STATE_RENDER_TARGET, true);
			capture(ctx, commandList, *pass.targets[currentCapture].texture);
			elapsed = 0;
			hasCapture = true;
			hasPreviousCapture = false;
			previousCapture = currentCapture;
		}
		else
		{
			elapsed += provider.params.timeDelta;
			if (elapsed >= CaptureInterval)
			{
				previousCapture = currentCapture;
				currentCapture = 1 - currentCapture;
				capture(ctx, commandList, *pass.targets[currentCapture].texture);
				elapsed = 0;
				hasPreviousCapture = true;
			}
		}

		auto matrix = XMLoadFloat4x4(&captureMatrices[currentCapture]);
		XMStoreFloat4x4(&params.Matrix, XMMatrixTranspose(matrix));
		params.Enabled = 1;
		auto material = provider.resources.materials.getMaterial("CloudShadowResolve")->Assign({}, { coverage.format });
		XMFLOAT4X4 inverseMatrix, previousMatrix;
		XMStoreFloat4x4(&inverseMatrix, XMMatrixTranspose(XMMatrixInverse(nullptr, matrix)));
		XMStoreFloat4x4(&previousMatrix, XMMatrixTranspose(XMLoadFloat4x4(&captureMatrices[previousCapture])));
		float blend = previousCapture == currentCapture ? 1.f : std::min(elapsed / CaptureInterval, 1.f);
		material->SetParameter("InvCloudShadowMatrix", &inverseMatrix, 16);
		material->SetParameter("PreviousCloudShadowMatrix", &previousMatrix, 16);
		material->SetParameter("CoverageBlend", &blend, 1);
		material->SetParameter("TexIdCurrentCoverage", &pass.targets[currentCapture].texture->view.srvHeapIndex, 1);
		material->SetParameter("TexIdPreviousCoverage", &pass.targets[previousCapture].texture->view.srvHeapIndex, 1);

		for (UINT i = 0; i < 2; ++i)
			pass.targets[i].texture->PrepareAsView(commandList, D3D12_RESOURCE_STATE_RENDER_TARGET);
		coverage.PrepareAsRenderTarget(commandList, D3D12_RESOURCE_STATE_RENDER_TARGET);
		ShaderConstantsProvider constants(provider.params, {}, *ctx.camera, coverage);
		MaterialDataStorage storage;
		material->GetBase()->BindSignature(commandList);
		material->LoadMaterialConstants(storage);
		material->UpdatePerFrame(storage, constants);
		material->BindPipeline(commandList);
		material->BindTextures(commandList);
		material->BindConstants(commandList, storage, constants);
		commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		commandList->DrawInstanced(3, 1, 0, 0);
		for (UINT i = 0; i < 2; ++i)
			pass.targets[i].texture->Transition(commandList, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
	}
	else
	{
		hasCapture = false;
		hasPreviousCapture = false;
	}
	memcpy(shadowParams.data[provider.params.frameIndex]->Memory(), &params, sizeof(params));
}

void SkyTask::capture(RenderContext& ctx, ID3D12GraphicsCommandList* commandList, GpuTexture2D& target)
{
	// Match basicClouds.hlsl's procedural displacement, not the index-only model's bounds.
	constexpr float Scale = 125.f;
	constexpr float HalfSize = 50.f * Scale;
	float minY = (-5.f + 5.f * std::min(provider.params.sky.CloudsAmount * 0.5f, 0.f)) * Scale;
	float maxY = (12.f - 5.f + 5.f * std::max(1.f + provider.params.sky.CloudsAmount * 0.5f, 0.f)) * Scale;
	Vector3 center = ctx.camera->getPosition();
	center.y = (minY + maxY) * 0.5f;
	BoundingBox bounds(center, { HalfSize, (maxY - minY) * 0.5f, HalfSize });
	float radius = Vector3(bounds.Extents).Length() + 1.f;
	Vector3 direction = provider.params.sky.SunDirection;
	direction.Normalize();
	Camera camera;
	camera.setOrthographicCamera(radius * 2, radius * 2, 1.f, radius * 2 + 2.f);
	camera.setPosition(center - direction * (radius + 1.f));
	camera.setDirection(direction);
	camera.updateMatrix();
	Vector3 corners[BoundingBox::CORNER_COUNT];
	bounds.GetCorners(corners);
	float halfWidth = 0, halfHeight = 0;
	for (const auto& corner : corners)
	{
		Vector3 viewCorner = Vector3::Transform(corner, camera.getViewMatrix());
		halfWidth = std::max(halfWidth, std::abs(viewCorner.x));
		halfHeight = std::max(halfHeight, std::abs(viewCorner.y));
	}
	camera.setOrthographicCamera((halfWidth + 1.f) * 2, (halfHeight + 1.f) * 2, 1.f, radius * 2 + 2.f);
	camera.updateMatrix();
	XMStoreFloat4x4(&captureMatrices[currentCapture], camera.getViewProjectionMatrix());
	target.PrepareAsRenderTarget(commandList, D3D12_RESOURCE_STATE_RENDER_TARGET, true);

	RenderObjectsStorage tmpStorage;
	RenderEntity entity(tmpStorage, *provider.services.get<SkyRendering>()->getClouds());
	entity.geometry.fromModel(provider.services.get<SkyRendering>()->getCloudShadowModel());
	entity.material = provider.resources.materials.getMaterial("BasicCloudsShadows");

	RenderObjectsVisibilityData sceneInfo;
	sceneInfo.visibility.push_back({ true });

	RenderQueue renderQueue;
	renderQueue.technique = MaterialTechnique::Default;
	renderQueue.targetFormats = { target.format };
	renderQueue.update({ EntityChange::Add, Order::Normal, &entity }, provider.resources);

	ShaderConstantsProvider constants(provider.params, sceneInfo, camera, *ctx.camera, target);
	renderQueue.renderObjects(constants, commandList);
}

CompositorTask::Execution SkyTask::getExecution(CompositorPass& pass) const
{
	return { RecordMode::Inline, Queue::Graphics };
}

void SkyTask::resize(CompositorPass&)
{
	hasCapture = false;
	hasPreviousCapture = false;
	elapsed = 0;
}
