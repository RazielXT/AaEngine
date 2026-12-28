#include "RenderObject/WaterSim/WaterSim.h"
#include "Scene/RenderWorld.h"
#include "Utils/Logger.h"
#include <cmath>
#include <format>

WaterSim::WaterSim()
{
}

WaterSim::~WaterSim()
{
}

const UINT TextureSize = WaterSim::HeightmapSize;
const UINT WaterModelSize = 33;

void WaterSim::initializeGpuResources(RenderSystem& renderSystem, GraphicsResources& resources, ResourceUploadBatch& batch)
{
	waterModel.CreateIndexBufferGrid(renderSystem.core.device, &batch, WaterModelSize);
	waterModel.bbox.Extents = { 150, 150, 150 };

	for (size_t i = 0; i < std::size(waterHeight); i++)
	{
		auto& w = waterHeight[i];
		w.InitUAV(renderSystem.core.device, TextureSize, TextureSize, DXGI_FORMAT_R32_FLOAT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		w.SetName("WaterSimWaterHeight" + std::to_string(i));
		resources.descriptors.createUAVView(w);
		resources.descriptors.createTextureView(w);
	}
	for (size_t i = 0; i < std::size(waterVelocity); i++)
	{
		auto& w = waterVelocity[i];
		w.InitUAV(renderSystem.core.device, TextureSize, TextureSize, DXGI_FORMAT_R32G32_FLOAT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		w.SetName("WaterSimWaterVelocity" + std::to_string(i));
		resources.descriptors.createUAVView(w);
		resources.descriptors.createTextureView(w);
	}

	waterNormalTexture.InitUAV(renderSystem.core.device, TextureSize, TextureSize, DXGI_FORMAT_R16G16_SNORM, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, { .mipLevels = 5 });
	waterNormalTexture.SetName("WaterNormalTexture");
	resources.descriptors.createUAVView(waterNormalTexture);
	resources.descriptors.createTextureView(waterNormalTexture);
	waterNormalTextureMips = resources.descriptors.createUAVMips(waterNormalTexture);

	waterFlowTexture.InitUAV(renderSystem.core.device, TextureSize, TextureSize, DXGI_FORMAT_R16G16_FLOAT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	waterFlowTexture.SetName("WaterFlowTexture");
	resources.descriptors.createUAVView(waterFlowTexture);
	resources.descriptors.createTextureView(waterFlowTexture);
	waterFlowTextureMips = resources.descriptors.createUAVMips(waterFlowTexture);

	waterHeightMeshTexture.InitUAV(renderSystem.core.device, TextureSize, TextureSize, DXGI_FORMAT_R32_FLOAT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	waterHeightMeshTexture.SetName("WaterHeightMeshTexture");
	resources.descriptors.createUAVView(waterHeightMeshTexture);
	resources.descriptors.createTextureView(waterHeightMeshTexture);

	waterMaterial = resources.materials.getMaterial("WaterLake", batch); 
	sceneRenderingStateBuffer = resources.shaderBuffers.CreateStructuredBuffer(sizeof(float) * 8, "SceneRenderingState");
	sceneRenderingStateInitialized = false;
	terrainHeight.Reset();
	resetSimulation();

	auto csShader = resources.shaders.getShader("cameraWaterStateCS", ShaderType::Compute, ShaderRef{ "waterSim/cameraWaterStateCS.hlsl", "CSMain", "cs_6_6" });
	cameraWaterStateCS.init(*renderSystem.core.device, *csShader);

	csShader = resources.shaders.getShader("waterInitializeCS", ShaderType::Compute, ShaderRef{ "waterSim/waterInitializeCS.hlsl", "CSMain", "cs_6_6" });
	initializeWaterCS.init(*renderSystem.core.device, *csShader);

	csShader = resources.shaders.getShader("momentumComputeShader", ShaderType::Compute, ShaderRef{ "waterSim/frenzySimMomentumCS.hlsl", "CS_Momentum", "cs_6_6" });
	momentumComputeShader.init(*renderSystem.core.device, *csShader);

	csShader = resources.shaders.getShader("continuityComputeShader", ShaderType::Compute, ShaderRef{ "waterSim/frenzySimContinuityCS.hlsl", "CS_Continuity", "cs_6_6" });
	continuityComputeShader.init(*renderSystem.core.device, *csShader);

	csShader = resources.shaders.getShader("watermapToTextureCS", ShaderType::Compute, ShaderRef{ "waterSim/watermapToTextureCS.hlsl", "CSMain", "cs_6_6" });
	waterToTextureCS.init(*renderSystem.core.device, *csShader);

	csShader = resources.shaders.getShader("waterAdjustCS", ShaderType::Compute, ShaderRef{ "waterSim/waterAdjustCS.hlsl", "CSMain", "cs_6_6" });
	waterAdjustCS.init(*renderSystem.core.device, *csShader);

	csShader = resources.shaders.getShader("waterSmoothCS", ShaderType::Compute, ShaderRef{ "waterSim/waterSmoothCS.hlsl", "CSMain", "cs_6_6" });
	waterSmoothCS.init(*renderSystem.core.device, *csShader);

	csShader = resources.shaders.getShader("waterInteractionCS", ShaderType::Compute, ShaderRef{ "waterSim/waterInteractionCS.hlsl", "CSMain", "cs_6_6" });
	interaction.initializeGpuResources(renderSystem, *csShader);

	generateXYMips4xCS.init(*renderSystem.core.device, "generateXYMips4xCS", resources.shaders);
}

void WaterSim::resetSimulation()
{
	++simulationRevision;
	waterInitialization = true;
	waterCurrentIdx = 0;
	updateDt = DtPerUpdate;
	sceneRenderingStateNeedsReset = true;
	interaction.reset();
	std::lock_guard lock(adjustmentsMutex);
	pendingAdjustments.clear();
}

void WaterSim::setInitialWaterLevel(RenderSystem& renderSystem, float height)
{
	if (!std::isfinite(height))
	{
		Logger::logError("Water initialization requires a finite height");
		return;
	}

	renderSystem.core.WaitForAllFrames();
	initialWaterHeight.Reset();
	initialWaterHeightSrvIndex = 0;
	initialWaterLevel = height;
	initialWaterMode = 0;
	resetSimulation();
}

bool WaterSim::setInitialWaterHeight(RenderSystem& renderSystem, const GpuTexture2D& texture)
{
	if (!texture.texture || !texture.view.srvHandle.ptr || texture.depthOrArraySize != 1 || texture.width != TextureSize ||
		texture.height != TextureSize || texture.format != DXGI_FORMAT_R32_FLOAT)
	{
		Logger::logError("Water initialization requires a 1024x1024 R32_FLOAT texture with an SRV");
		return false;
	}

	renderSystem.core.WaitForAllFrames();
	initialWaterHeight = texture.texture;
	initialWaterHeightSrvIndex = texture.view.srvHeapIndex;
	initialWaterMode = 1;
	resetSimulation();
	return true;
}

bool WaterSim::setInitialWaterHeightMap(RenderSystem& renderSystem, const FileTexture& texture, float minimum, float maximum)
{
	if (!texture.texture || !texture.srvHandle.ptr || !std::isfinite(minimum) ||
		!std::isfinite(maximum) || maximum < minimum)
	{
		Logger::logError("Invalid water initialization heightmap or height range");
		return false;
	}
	renderSystem.core.WaitForAllFrames();
	initialWaterHeight = texture.texture;
	initialWaterHeightSrvIndex = texture.srvHeapIndex;
	initialWaterLevel = minimum;
	initialWaterMaximum = maximum;
	initialWaterMode = 2;
	resetSimulation();
	return true;
}

bool WaterSim::setTerrainHeightmap(RenderSystem& renderSystem, const GpuTexture2D& texture)
{
	if (!texture.texture || !texture.view.srvHandle.ptr || texture.depthOrArraySize != 1 || texture.width != TextureSize ||
		texture.height != TextureSize ||
		(texture.format != DXGI_FORMAT_R16_UNORM && texture.format != DXGI_FORMAT_R32_FLOAT))
	{
		Logger::logError("Water terrain requires a 1024x1024 R16_UNORM or R32_FLOAT texture with an SRV");
		return false;
	}

	renderSystem.core.WaitForAllFrames();
	terrainHeight = texture.texture;
	terrainHeightSrvIndex = texture.view.srvHeapIndex;
	resetSimulation();
	return true;
}

void WaterSim::initializeTarget(RenderSystem& renderSystem, const GpuTexture2D& texture, RenderWorld& renderWorld, Vector2 size, Vector3 center)
{
	if (entity)
	{
		Logger::logError("Detach the existing water before initializing a new target");
		return;
	}
	if (!std::isfinite(size.x) || !std::isfinite(size.y) || size.x <= 0.0f || size.y <= 0.0f ||
		!std::isfinite(center.x) || !std::isfinite(center.y) || !std::isfinite(center.z))
	{
		Logger::logError("Water target requires finite coordinates and positive dimensions");
		return;
	}
	if (!setTerrainHeightmap(renderSystem, texture))
		return;

	auto e = renderWorld.createEntity(EntityCreateProperties{ .order = Order::Transparent });
	entity = e;
	waterGridTiles.Initialize({ size.x, size.x }, center, 10);
	waterGridMesh.create(waterGridTiles.MaxInstances);
	e->geometry.fromInstancedModel(waterModel, 0, waterGridMesh.gpuBuffer.data[0].GpuAddress());
	e->material = waterMaterial;
	e->Material().setParam("TexIdHeightmap", waterHeightMeshTexture.view.srvHeapIndex);
	e->Material().setParam("TexIdFlowmap", waterFlowTexture.view.srvHeapIndex);
	e->Material().setParam("TexIdMeshNormal", waterNormalTexture.view.srvHeapIndex);
	configureTarget(size, center, 1000.0f, center.y + 400.0f);
}

void WaterSim::configureTarget(Vector2 size, Vector3 origin, float terrainHeight, float surfaceHeight)
{
	if (!entity)
		return;
	planeSize = size;
	planeOrigin = origin;
	worldSize = size * (TextureSize / (TextureSize - 64.f));
	worldCenter = origin;
	auto worldOffset = worldSize * (32.f / TextureSize);
	worldCenter.x -= worldOffset.x;
	worldCenter.z -= worldOffset.y;
	worldHeightScale = terrainHeight / 50.0f;
	waterGridTiles = GridLODSystem{};
	waterGridTiles.Initialize({ size.x, size.x }, origin, 10);
	entity->setBoundingBox(BoundingBox({ size.x * 0.5f, surfaceHeight - origin.y, size.y * 0.5f },
		{ size.x * 0.5f, terrainHeight, size.y * 0.5f }));
	entity->Material().setParam("WaterAspect", size.y / size.x);
	entity->setPosition(origin);
}

void WaterSim::update(RenderSystem& renderSystem, ID3D12GraphicsCommandList* commandList, float dt, UINT frameIdx, Vector3 cameraPos)
{
	if (!entity || !terrainHeight)
		return;

	CommandsMarker marker(commandList, "WaterSimGrid", PixColor::Crimson);

	if (updateLod)
	{
		lodTiles.clear();
		auto gridCamera = cameraPos;
		gridCamera.z = planeOrigin.z + (cameraPos.z - planeOrigin.z) * planeSize.x / planeSize.y;
		waterGridTiles.BuildLOD(lodTiles, gridCamera, {}, { worldHeightScale, planeSize.x });
		waterGridMesh.update(entity->geometry, (UINT)lodTiles.size(), lodTiles.data(), (UINT)lodTiles.size() * sizeof(TileData), frameIdx);
	}

	lastCameraPos = cameraPos;

	interaction.buildRequest();
}

void WaterSim::updateCompute(RenderSystem& renderSystem, ID3D12GraphicsCommandList* computeList, float dt, UINT)
{
	if (!entity || !terrainHeight)
	{
		if (sceneRenderingStateBuffer && sceneRenderingStateNeedsReset)
		{
			auto toUav = CD3DX12_RESOURCE_BARRIER::Transition(sceneRenderingStateBuffer.Get(),
				sceneRenderingStateInitialized ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE : D3D12_RESOURCE_STATE_COMMON,
				D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
			computeList->ResourceBarrier(1, &toUav);
			CameraWaterStateCS::DispatchParams params{};
			params.resetState = 2;
			cameraWaterStateCS.dispatch(computeList, params, sceneRenderingStateBuffer.Get());
			auto barrier = CD3DX12_RESOURCE_BARRIER::UAV(sceneRenderingStateBuffer.Get());
			computeList->ResourceBarrier(1, &barrier);
			auto toSrv = CD3DX12_RESOURCE_BARRIER::Transition(sceneRenderingStateBuffer.Get(),
				D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
			computeList->ResourceBarrier(1, &toSrv);
			sceneRenderingStateNeedsReset = false;
			sceneRenderingStateInitialized = true;
		}
		return;
	}

	float waterVisibilityDistance;
	if (!entity->GetMaterialParam("WaterFade", &waterVisibilityDistance))
	{
		Logger::logError("Water material is missing WaterFade");
		return;
	}

	CommandsMarker marker(computeList, "WaterSim", PixColor::LightBlue);
	UINT waterResultIdx = 0;
	UINT smoothOutputIdx = 0;

	if (waterInitialization)
	{
		for (UINT i = 0; i < FrameCount; ++i)
		{
			initializeWaterCS.dispatch(computeList, TextureSize, initialWaterHeightSrvIndex,
				waterHeight[i].view.uavHeapIndex, waterVelocity[i].view.uavHeapIndex,
				initialWaterMode, initialWaterLevel, initialWaterMaximum);
			D3D12_RESOURCE_BARRIER barriers[] = {
				CD3DX12_RESOURCE_BARRIER::UAV(waterHeight[i].texture.Get()),
				CD3DX12_RESOURCE_BARRIER::UAV(waterVelocity[i].texture.Get())
			};
			computeList->ResourceBarrier(static_cast<UINT>(std::size(barriers)), barriers);
		}
		waterInitialization = false;
	}
	else
	{
		if (!updateWater)
			return;

		updateDt += dt;
		if (updateDt < DtPerUpdate)
			return;

		while (updateDt >= DtPerUpdate)
			updateDt -= DtPerUpdate;

		const UINT WaterComputeIterations = 2;
		const UINT waterPrevIdx = (waterCurrentIdx == 0) ? (WaterComputeIterations - 1) : (waterCurrentIdx - 1);
		const UINT BuffersCount = 2;
		waterResultIdx = (waterPrevIdx + WaterComputeIterations) % BuffersCount;

		// Apply pending water adjustments
		{
			std::lock_guard lock(adjustmentsMutex);
			for (const auto& adj : pendingAdjustments)
			{
				float texelX = (adj.worldPosition.x - worldCenter.x) / worldSize.x;
				float texelY = (adj.worldPosition.z - worldCenter.z) / worldSize.y;
				float radiusTexels = adj.radius / worldSize.x * TextureSize;

				waterAdjustCS.dispatch(computeList, TextureSize, { texelX * TextureSize, texelY * TextureSize }, radiusTexels, adj.heightDelta * dt, waterHeight[waterPrevIdx].view.uavHeapIndex);
			}
			if (!pendingAdjustments.empty())
			{
				auto uavb = CD3DX12_RESOURCE_BARRIER::UAV(waterHeight[waterPrevIdx].texture.Get());
				D3D12_RESOURCE_BARRIER barriers[] = { uavb };
				computeList->ResourceBarrier(1, barriers);
				pendingAdjustments.clear();
			}
		}

		WaterSimTextures t =
		{
			terrainHeightSrvIndex,
			waterHeight[waterPrevIdx].view.uavHeapIndex,
			waterVelocity[waterPrevIdx].view.uavHeapIndex,
			waterHeight[waterCurrentIdx].view.uavHeapIndex,
			waterVelocity[waterCurrentIdx].view.uavHeapIndex
		};
		WaterSimTextures t2 =
		{
			terrainHeightSrvIndex,
			waterHeight[waterCurrentIdx].view.uavHeapIndex,
			waterVelocity[waterCurrentIdx].view.uavHeapIndex,
			waterHeight[waterPrevIdx].view.uavHeapIndex,
			waterVelocity[waterPrevIdx].view.uavHeapIndex
		};

		auto safeTime = DtPerUpdate * 0.25f;
		const float gridSpacing = 0.1f;

		{
			momentumComputeShader.dispatch(computeList, TextureSize, safeTime, gridSpacing, t);

			auto uavb = CD3DX12_RESOURCE_BARRIER::UAV(waterVelocity[waterCurrentIdx].texture.Get());
			computeList->ResourceBarrier(1, &uavb);

			continuityComputeShader.dispatch(computeList, TextureSize, safeTime, gridSpacing, t);

			uavb = CD3DX12_RESOURCE_BARRIER::UAV(waterHeight[waterCurrentIdx].texture.Get());
			computeList->ResourceBarrier(1, &uavb);
		}
		{
			momentumComputeShader.dispatch(computeList, TextureSize, safeTime, gridSpacing, t2);

			auto uavb = CD3DX12_RESOURCE_BARRIER::UAV(waterVelocity[waterPrevIdx].texture.Get());
			computeList->ResourceBarrier(1, &uavb);

			continuityComputeShader.dispatch(computeList, TextureSize, safeTime, gridSpacing, t2);

			uavb = CD3DX12_RESOURCE_BARRIER::UAV(waterHeight[waterPrevIdx].texture.Get());
			computeList->ResourceBarrier(1, &uavb);
		}

		// Smooth sharp water height features (volume-conserving edge-flux)
		smoothOutputIdx = 1 - waterResultIdx;
		{
			waterSmoothCS.dispatch(computeList, TextureSize, 0.4f,
				terrainHeightSrvIndex,
				waterHeight[waterResultIdx].view.uavHeapIndex,
				waterHeight[smoothOutputIdx].view.uavHeapIndex);

			auto uavb = CD3DX12_RESOURCE_BARRIER::UAV(waterHeight[smoothOutputIdx].texture.Get());
			computeList->ResourceBarrier(1, &uavb);
		}
		waterCurrentIdx = (waterCurrentIdx + 1) % BuffersCount;
	}

	waterHeight[smoothOutputIdx].Transition(computeList, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
	waterVelocity[waterResultIdx].Transition(computeList, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
	waterToTextureCS.dispatch(computeList, waterHeight[smoothOutputIdx].view.srvHeapIndex,
		waterVelocity[waterResultIdx].view.srvHeapIndex, TextureSize, TextureSize,
		waterNormalTexture.view.uavHandle, waterHeightMeshTexture.view.uavHandle,
		waterFlowTexture.view.uavHandle, worldSize, worldHeightScale);
	D3D12_RESOURCE_BARRIER mipBarriers[] = {
		CD3DX12_RESOURCE_BARRIER::UAV(waterNormalTexture.texture.Get()),
		CD3DX12_RESOURCE_BARRIER::UAV(waterFlowTexture.texture.Get())
	};
	computeList->ResourceBarrier(static_cast<UINT>(std::size(mipBarriers)), mipBarriers);
	generateXYMips4xCS.dispatch(computeList, TextureSize, waterNormalTextureMips);
	generateXYMips4xCS.dispatch(computeList, TextureSize, waterFlowTextureMips);

	interaction.dispatchCompute(computeList, waterHeight[smoothOutputIdx], waterVelocity[waterResultIdx], planeOrigin, planeSize, worldHeightScale * 50.0f);

	if (sceneRenderingStateBuffer)
	{
		auto toUav = CD3DX12_RESOURCE_BARRIER::Transition(
			sceneRenderingStateBuffer.Get(),
			sceneRenderingStateInitialized ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE : D3D12_RESOURCE_STATE_COMMON,
			D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		computeList->ResourceBarrier(1, &toUav);

		CameraWaterStateCS::DispatchParams params;
		params.waterHeightSrvIndex = waterHeight[smoothOutputIdx].view.srvHeapIndex;
		params.dt = DtPerUpdate;
		params.worldCenter = { planeOrigin.x, planeOrigin.z };
		params.worldSize = planeSize;
		params.cameraPosition = lastCameraPos;
		params.waterHeightScale = worldHeightScale * 50.0f;
		params.waterHeightStart = worldCenter.y;
		params.dryingSpeed = 1.1f;
		params.resetState = sceneRenderingStateNeedsReset ? 1 : 0;
		entity->GetMaterialParam("WaterColor", &params.waterColor);
		params.waterVisibilityDistance = waterVisibilityDistance;
		cameraWaterStateCS.dispatch(computeList, params, sceneRenderingStateBuffer.Get());

		auto uavBarrier = CD3DX12_RESOURCE_BARRIER::UAV(sceneRenderingStateBuffer.Get());
		computeList->ResourceBarrier(1, &uavBarrier);

		auto toSrv = CD3DX12_RESOURCE_BARRIER::Transition(
			sceneRenderingStateBuffer.Get(),
			D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
			D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
		computeList->ResourceBarrier(1, &toSrv);

		sceneRenderingStateNeedsReset = false;
		sceneRenderingStateInitialized = true;
	}

	waterVelocity[waterResultIdx].Transition(computeList, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	waterHeight[smoothOutputIdx].Transition(computeList, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
}

void WaterSim::clear()
{
}

void WaterSim::detach(RenderWorld& renderWorld)
{
	if (!entity)
		return;

	renderWorld.removeEntity(entity);
	entity = nullptr;
	resetSimulation();
}

void WaterSim::enableLodUpdating(bool enable)
{
	updateLod = enable;
}

void WaterSim::enableWaterUpdating(bool enable)
{
	updateWater = enable;
}

void WaterSim::addAdjustment(const WaterAdjustment& adjustment)
{
	std::lock_guard lock(adjustmentsMutex);
	pendingAdjustments.push_back(adjustment);
}

void WaterSim::prepareForRendering(ID3D12GraphicsCommandList* commandList)
{
	waterNormalTexture.Transition(commandList, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
	waterFlowTexture.Transition(commandList, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
	waterHeightMeshTexture.Transition(commandList, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
}

void WaterSim::prepareAfterRendering(ID3D12GraphicsCommandList* commandList)
{
	waterNormalTexture.Transition(commandList, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	waterFlowTexture.Transition(commandList, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	waterHeightMeshTexture.Transition(commandList, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
}

void WaterSim::submitInteractionQueries(const std::vector<InteractionQuery>& queries)
{
	interaction.submitQueries(queries);
}

bool WaterSim::consumeInteractionResults(std::vector<InteractionResult>& outResults)
{
	return interaction.consumeResults(outResults);
}
