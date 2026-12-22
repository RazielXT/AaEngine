#include "RenderObject/Terrain/ProgressiveTerrain.h"
#include "Resources/Textures/TextureResources.h"
#include "Resources/GraphicsResources.h"
#include "Scene/RenderWorld.h"
#include <format>
#include "RenderCore/Voxels/anisoSeparate/AnisoSeparateVoxelization.h"
#include "Utils/Logger.h"
#include <cmath>
#include <limits>

const UINT TextureSize = 1024;
const UINT TerrainModelSize = 33;

const UINT MinMaxResolution = TextureSize / 64;

ProgressiveTerrain::ProgressiveTerrain()
{
}

ProgressiveTerrain::~ProgressiveTerrain()
{
	updateCtx.running = false;

	for (auto& work : chunkUpdateThreads)
	{
		SetEvent(work.eventBegin);
		work.worker.join();
		CloseHandle(work.eventBegin);
		CloseHandle(work.eventFinish);
	}
}

void ProgressiveTerrain::initialize(RenderSystem& renderSystem, GraphicsResources& resources, ResourceUploadBatch& batch, RenderWorld& renderWorld)
{
	if (!heightmapRequests.empty())
		Logger::logWarning("Discarding pending terrain heightmap requests during terrain initialization");
	heightmapRequests.clear();
	gridCenterChunk = { 0, 0 };

	terrainTexture = resources.textures.loadFile(*renderSystem.core.device, batch, "Mountain Range Height Map PNG.png");
	resources.descriptors.createTextureView(*terrainTexture);

	params.tileSize = 1000.f;
	params.tileHeight = 1000.f;
	params.tileCenterOffset = { params.tileSize * -0.5f, params.tileHeight * -0.5f, params.tileSize * -0.5f };

	terrainLod.Initialize({ params.tileSize, params.tileSize }, params.tileCenterOffset, 9);

	terrainModel.CreateIndexBufferGrid(renderSystem.core.device, &batch, TerrainModelSize);
	terrainModel.bbox.Extents = { params.tileSize * 0.5f, params.tileHeight * 0.5f, params.tileSize * 0.5f };
	terrainModel.bbox.Center = { params.tileSize * 0.5f, params.tileHeight * 0.5f, params.tileSize * 0.5f };

	for (int x = 0; x < GridsSize; x++)
		for (int y = 0; y < GridsSize; y++)
		{
			auto& terrainHeight = terrainGridHeight[x][y];
			auto& terrainNormal = terrainGridNormal[x][y];
			auto& terrainNormalMips = terrainGridNormalMips[x][y];

			terrainHeight.InitUAV(renderSystem.core.device, TextureSize, TextureSize, DXGI_FORMAT_R16_UNORM, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
			terrainHeight.SetName("TerrainHeight");
			resources.descriptors.createUAVView(terrainHeight);
			resources.descriptors.createTextureView(terrainHeight);

			terrainNormal.InitUAV(renderSystem.core.device, TextureSize, TextureSize, DXGI_FORMAT_R8G8_SNORM, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, { .mipLevels = 5 });
			terrainNormal.SetName("TerrainNormal");
			resources.descriptors.createUAVView(terrainNormal);
			resources.descriptors.createTextureView(terrainNormal);
			terrainNormalMips = resources.descriptors.createUAVMips(terrainNormal);

			auto& heightMinMax = minmax[x][y];

			auto& heightMinMaxHi = heightMinMax.terrainHeightMinMax;
			heightMinMaxHi.InitUAV(renderSystem.core.device, TextureSize / 8, TextureSize / 8, DXGI_FORMAT_R16G16_FLOAT, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
			heightMinMaxHi.SetName("TerrainHeightMinMaxHi");
			resources.descriptors.createUAVView(heightMinMaxHi);
			resources.descriptors.createTextureView(heightMinMaxHi);

			auto& heightMinMaxLow = heightMinMax.terrainHeightMinMaxLow;
			heightMinMaxLow.InitUAV(renderSystem.core.device, TextureSize / 64, TextureSize / 64, DXGI_FORMAT_R32G32_FLOAT, D3D12_RESOURCE_STATE_COPY_SOURCE);
			heightMinMaxLow.SetName("TerrainHeightMinMaxLow");
			resources.descriptors.createUAVView(heightMinMaxLow);
			resources.descriptors.createTextureView(heightMinMaxLow);

			heightMinMax.readback.init(renderSystem.core.device, heightMinMaxLow.width, heightMinMaxLow.height, heightMinMaxLow.format);
			heightMinMax.minmaxData.init(TextureSize / 64, params.tileHeight * 0.5f);

#ifdef TERRAIN_MINMAX_DEBUG
			auto model = resources.models.getCoreModel("centeredBox.mesh");
			auto materialMin = resources.materials.getMaterial("Red");
			auto materialMax = resources.materials.getMaterial("Blue");

			for (auto& e : heightMinMax.debugEntities)
			{
				float scale = params.tileSize / MinMaxResolution;

				e[0] = renderWorld.createEntity();
				e[0]->geometry.fromModel(*model);
				e[0]->setBoundingBox(model->bbox);
				e[0]->material = materialMin;
				e[0]->setScale(Vector3(scale, 1, scale));

				e[1] = renderWorld.createEntity();
				e[1]->geometry.fromModel(*model);
				e[1]->setBoundingBox(model->bbox);
				e[1]->material = materialMax;
				e[1]->setScale(Vector3(scale, 1, scale));
			}
#endif
			// Toroidal-consistent world coord: slot x maps to world x for x<=2, x-5 for x>2
			// This ensures wrapIndex(worldCoord, GridsSize) == slot index
			int wx = x > (int)GridsSize / 2 ? x - (int)GridsSize : x;
			int wy = y > (int)GridsSize / 2 ? y - (int)GridsSize : y;

			chunkWorldCoord[x][y] = { wx, wy };
			chunkDirty[x][y] = true;
		}

	// One entity for the whole 5x5 grid, with one combined instancing buffer per view
	// (main + 4 shadow cascades + 4 voxelize), each sized to hold tiles from all chunks.
	const UINT combinedMaxInstances = GridsSize * GridsSize * terrainLod.MaxInstances;
	mesh.create(combinedMaxInstances);
	for (auto& m : shadowMesh)
		m.create(combinedMaxInstances);
	for (auto& vm : voxelizeMesh)
		vm.create(combinedMaxInstances);

	entity = renderWorld.createEntity();
	entity->geometry.fromInstancedModel(terrainModel, 0, mesh.gpuBuffer.data[0].GpuAddress());
	// Bounding box spans the whole 5x5 grid, local to the grid-center chunk's min corner.
	entity->setBoundingBox(BoundingBox(
		{ params.tileSize * 0.5f, params.tileHeight * 0.5f, params.tileSize * 0.5f },
		{ params.tileSize * (GridsSize * 0.5f), params.tileHeight * 0.5f, params.tileSize * (GridsSize * 0.5f) }));
	entity->material = resources.materials.getMaterial("MountainTerrainGrid", batch);

	entity->geometry.viewVariants = &geometryViews.variants;

	for (auto& g : geometryViews.viewGeometries)
		g = entity->geometry;

	entity->setPosition(params.chunkWorldMin(gridCenterChunk, params.tileSize));

	for (UINT i = 0; auto& work : chunkUpdateThreads)
	{
		work.eventBegin = CreateEvent(NULL, FALSE, FALSE, NULL);
		work.eventFinish = CreateEvent(NULL, FALSE, FALSE, NULL);

		work.worker = std::thread([this, &work, &renderSystem, idx = i++]
			{
				while (WaitForSingleObject(work.eventBegin, INFINITE) == WAIT_OBJECT_0 && updateCtx.running)
				{
					runChunkUpdateThread(idx);
					SetEvent(work.eventFinish);
				}
			});
	}

	auto csShader = resources.shaders.getShader("generateHeightmapNormalsCS", ShaderType::Compute, ShaderRef{ "grid/generateHeightmapNormalsCS.hlsl", "CSMain", "cs_6_6" });
	heightmapToNormalCS.init(*renderSystem.core.device, *csShader);

	generateNormalMipsCS.init(*renderSystem.core.device, "generateXYMips4xCS", resources.shaders);
	csShader = resources.shaders.getShader("generateHeightmapCS", ShaderType::Compute, ShaderRef{ "terrain/terrainGridHeightmapCS.hlsl", "CSMain", "cs_6_6" });
	generateHeightmapCS.init(*renderSystem.core.device, *csShader);

	csShader = resources.shaders.getShader("terrainExtractHeightmapCS", ShaderType::Compute, ShaderRef{ "terrain/terrainExtractHeightmapCS.hlsl", "CSMain", "cs_6_6" });
	extractHeightmapCS.init(*renderSystem.core.device, *csShader);

	csShader = resources.shaders.getShader("heightmapMinMaxCS", ShaderType::Compute, ShaderRef{ "terrain/terrainHeightmapMinMaxCS.hlsl", "CSMain", "cs_6_6" });
	heightmapMinMaxCS.init(*renderSystem.core.device, *csShader);
	csShader = resources.shaders.getShader("heightmapMinMaxCS2", ShaderType::Compute, ShaderRef{ "terrain/terrainHeightmapMinMaxCS.hlsl", "CSMain", "cs_6_6", {{ "GRID_NO_PADDING", "1" }} });
	heightmapMinMaxCS2.init(*renderSystem.core.device, *csShader);
}

bool ProgressiveTerrain::scheduleHeightmap(RenderSystem& renderSystem, const GpuTexture2D& output, Vector2 worldMin, Vector2 worldSize)
{
	if (!entity || params.tileSize <= 0.0f || !output.texture || !output.view.uavHandle.ptr ||
		output.depthOrArraySize != 1 || !output.width || !output.height ||
		(output.format != DXGI_FORMAT_R16_UNORM && output.format != DXGI_FORMAT_R32_FLOAT) ||
		!(output.texture->GetDesc().Flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS) ||
		!std::isfinite(worldMin.x) || !std::isfinite(worldMin.y) ||
		!std::isfinite(worldSize.x) || !std::isfinite(worldSize.y) ||
		worldSize.x <= 0.0f || worldSize.y <= 0.0f ||
		!std::isfinite(worldMin.x + worldSize.x) || !std::isfinite(worldMin.y + worldSize.y))
	{
		Logger::logError("Invalid terrain heightmap extraction request");
		return false;
	}

	for (const auto& column : terrainGridHeight)
		for (const auto& source : column)
			if (source.texture.Get() == output.texture.Get())
			{
				Logger::logError("Terrain heightmap extraction output cannot be a source chunk");
				return false;
			}

	renderSystem.core.WaitForAllFrames();
	heightmapRequests.push_back({ output.texture, output.view.uavHeapIndex,
		{ output.width, output.height }, worldMin, worldSize });
	return true;
}

void ProgressiveTerrain::generateScheduledHeightmaps(ID3D12GraphicsCommandList* commandList)
{
	if (heightmapRequests.empty())
		return;

	static_assert(GridsSize == TerrainExtractHeightmapCS::ChunkCount);
	TerrainExtractHeightmapCS::Input input{};
	input.heightmaps.fill((std::numeric_limits<UINT>::max)());
	input.gridMinChunk = { gridCenterChunk.x - static_cast<int>(GridsSize / 2),
		gridCenterChunk.y - static_cast<int>(GridsSize / 2) };
	const auto gridMin = params.chunkWorldMin(input.gridMinChunk, params.tileSize);
	input.gridWorldMin = { gridMin.x, gridMin.z };
	input.inverseChunkSize = 1.0f / params.tileSize;
	for (UINT x = 0; x < GridsSize; ++x)
		for (UINT y = 0; y < GridsSize; ++y)
			if (!chunkDirty[x][y])
				input.heightmaps[x + y * GridsSize] = terrainGridHeight[x][y].view.srvHeapIndex;

	for (const auto& request : heightmapRequests)
	{
		input.worldMin = request.worldMin;
		input.worldSize = request.worldSize;
		input.output = request.outputUavIndex;
		input.dimensions = request.dimensions;

		auto toUav = CD3DX12_RESOURCE_BARRIER::Transition(request.output.Get(),
			D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		commandList->ResourceBarrier(1, &toUav);
		extractHeightmapCS.dispatch(commandList, input);
		auto toSrv = CD3DX12_RESOURCE_BARRIER::Transition(request.output.Get(),
			D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
		commandList->ResourceBarrier(1, &toSrv);
	}
	heightmapRequests.clear();
}

void ProgressiveTerrain::detach(RenderWorld& renderWorld)
{
	if (!entity)
		return;

	renderWorld.removeEntity(entity);
	entity = nullptr;
}

void ProgressiveTerrain::regenerateChunk(ID3D12GraphicsCommandList* commandList, int x, int y)
{
	auto& terrainHeight = terrainGridHeight[x][y];
	auto& terrainNormal = terrainGridNormal[x][y];
	auto& terrainNormalMips = terrainGridNormalMips[x][y];

	auto& heightmapMinMax = minmax[x][y];
	auto& heightmapMinMaxHi = heightmapMinMax.terrainHeightMinMax;
	auto& heightmapMinMaxLow = heightmapMinMax.terrainHeightMinMaxLow;

	TextureTransitions<4> tr;
	tr.add(terrainTexture->texture.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
	tr.add(&terrainNormal, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	tr.add(&heightmapMinMaxHi, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	tr.add(&terrainHeight, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	tr.push(commandList);

	generateHeightmapCS.dispatch(commandList, TextureSize, TextureSize, terrainHeight.view.uavHandle, { chunkWorldCoord[x][y], terrainTexture->srvHeapIndex });

	tr.addUav(terrainHeight.texture.Get());
	tr.add(terrainHeight.texture.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
	tr.push(commandList);

	heightmapMinMaxCS.dispatch(commandList, TextureSize, TextureSize, terrainHeight.view.srvHandle, heightmapMinMaxHi.view.uavHandle);
	tr.addUav(heightmapMinMaxHi.texture.Get());
	tr.add(heightmapMinMaxHi.texture.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
	tr.add(&heightmapMinMaxLow, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	tr.push(commandList);
	heightmapMinMaxCS2.dispatch(commandList, TextureSize / 8, TextureSize / 8, heightmapMinMaxHi.view.srvHandle, heightmapMinMaxLow.view.uavHandle);

	heightmapToNormalCS.dispatch(commandList, terrainHeight.view.srvHeapIndex, terrainNormal.view.uavHeapIndex, TextureSize, TextureSize, 50, 102.4f);

	auto uavb2 = CD3DX12_RESOURCE_BARRIER::UAV(terrainNormal.texture.Get());
	commandList->ResourceBarrier(1, &uavb2);

	generateNormalMipsCS.dispatch(commandList, TextureSize, terrainNormalMips);

	tr.add(terrainTexture->texture.Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
	tr.add(&terrainNormal, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
	tr.add(&heightmapMinMaxLow, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
	tr.push(commandList);

	heightmapMinMax.readback.copyFrom(commandList, heightmapMinMaxLow.texture.Get());
	heightmapMinMax.scheduledReadback = true;
}

void ProgressiveTerrain::update(ID3D12GraphicsCommandList* commandList, const Camera& camera, const ShadowMaps& shadows, UINT frameIdx)
{
	if (!updateLod)
	{
		generateScheduledHeightmaps(commandList);
		return;
	}

	XMINT2 cameraChunk = params.gridCenterAt(camera.getPosition(), params.tileSize, GridsSize);

	if (cameraChunk.x != gridCenterChunk.x || cameraChunk.y != gridCenterChunk.y)
	{
		gridCenterChunk = cameraChunk;
		entity->setPosition(params.chunkWorldMin(gridCenterChunk, params.tileSize));

		for (int x = 0; x < (int)GridsSize; x++)
			for (int y = 0; y < (int)GridsSize; y++)
			{
				XMINT2 desired = { gridCenterChunk.x + x - 2, gridCenterChunk.y + y - 2 };
				int ax = TerrainGridParams::wrapIndex(desired.x, GridsSize);
				int ay = TerrainGridParams::wrapIndex(desired.y, GridsSize);

				if (chunkWorldCoord[ax][ay].x != desired.x || chunkWorldCoord[ax][ay].y != desired.y)
				{
					chunkWorldCoord[ax][ay] = desired;
					chunkDirty[ax][ay] = true;
				}
			}
	}

	regeneratedChunks.clear();

	for (int x = 0; x < (int)GridsSize; x++)
		for (int y = 0; y < (int)GridsSize; y++)
		{
			if (auto& mm = minmax[x][y]; mm.scheduledReadback)
			{
				if (auto data = mm.readback.map())
				{
					mm.minmaxData.load(data, mm.readback.getRowPitch());
					mm.readback.unmap();
				}
				mm.scheduledReadback = false;

#ifdef TERRAIN_MINMAX_DEBUG
				for (UINT i = 0; auto& e : mm.debugEntities)
				{
					UINT gridX = i % MinMaxResolution;
					UINT gridY = i / MinMaxResolution;
					auto mimMaxValues = mm.minmaxData.get(0, gridX, gridY);
					i++;

					// The data in slot (x,y) belongs to chunk chunkWorldCoord[x][y]. The grid is
					// stored toroidally, so the slot index does NOT map linearly to a world coord
					// (gridCenterChunk + (x-2,y-2) is only correct when gridCenterChunk % GridsSize == 2).
					XMINT2 coords = chunkWorldCoord[x][y];
					float offsetStep = params.tileSize / MinMaxResolution;

					//box is centered so half offset to move entity to its map area
					auto pos = params.chunkWorldMin(coords, params.tileSize) + Vector3(gridX * offsetStep + offsetStep * 0.5f, 0 , gridY * offsetStep + offsetStep * 0.5f);
					pos.y = mimMaxValues.x;
					e[0]->setPosition(pos);
					pos.y = mimMaxValues.y;
					e[1]->setPosition(pos);
				}
#endif
			}
			if (chunkDirty[x][y])
			{
				regenerateChunk(commandList, x, y);
				chunkDirty[x][y] = false;
				regeneratedChunks.push_back(chunkWorldCoord[x][y]);
			}
		}

	generateScheduledHeightmaps(commandList);
	dispatchChunkUpdates(camera, shadows, frameIdx);

	if (postUpdateCallback)
		postUpdateCallback(commandList, *this);
}

void ProgressiveTerrain::updateFinish()
{
	if (!updateLod)
		return;

	waitForChunkUpdates();
}

void ProgressiveTerrain::dispatchChunkUpdates(const Camera& camera, const ShadowMaps& shadows, UINT frameIdx)
{
	updateCtx.camera = &camera;
	updateCtx.shadows = &shadows;
	updateCtx.frameIdx = frameIdx;

	for (auto& work : chunkUpdateThreads)
	{
		SetEvent(work.eventBegin);
	}
}

void ProgressiveTerrain::runChunkUpdateThread(UINT threadIndex)
{

	const auto& camera = *updateCtx.camera;
	auto& lodTiles = terrainLodTiles[threadIndex];
	lodTiles.clear();

	BoundingOrientedBox shadowBbox;
	if (threadIndex >= 1 && threadIndex <= 4) //shadow camera 1-4
	{
		UINT i = threadIndex - 1;
		auto& shadowCamera = updateCtx.shadows->cascades[i].camera;
		shadowBbox = shadowCamera.prepareOrientedBox();
	}

	for (int x = 0; x < (int)GridsSize; x++)
		for (int y = 0; y < (int)GridsSize; y++)
		{
			// Chunk coord relative to grid center -> per-tile render offset from the entity origin.
			XMINT2 relChunk = { chunkWorldCoord[x][y].x - gridCenterChunk.x, chunkWorldCoord[x][y].y - gridCenterChunk.y };
			GridLODSystem::BuildCtx ctx{ params.tileHeight, params.tileSize, (uint32_t)(x + y * GridsSize),
				relChunk.x, relChunk.y, terrainGridHeight[x][y].view.srvHeapIndex, terrainGridNormal[x][y].view.srvHeapIndex };

			if (threadIndex == 0) // main camera
			{
				terrainLod.BuildLOD(lodTiles, camera.getPosition(), camera.prepareFrustum(), minmax[x][y].minmaxData, chunkWorldCoord[x][y], ctx);
			}
			else if (threadIndex >= 1 && threadIndex <= 4) //shadow camera 1-4
			{
				UINT i = threadIndex - 1;
				const UINT tileLod[] = { 9, 9, 7, 5 };
				terrainLod.BuildLOD(lodTiles, camera.getPosition(), shadowBbox, minmax[x][y].minmaxData, chunkWorldCoord[x][y], ctx, tileLod[i]);
			}
			else //voxelize camera 1-4
			{
				UINT i = threadIndex - 5;

				auto cascadeExtends = AnisoSeparateVoxelization::CascadeExtends[i];
				Vector2 voxelizeExtends = Vector2(cascadeExtends, cascadeExtends) * 1.5f;
				Vector2 p = { camera.getPosition().x, camera.getPosition().z };
				const UINT tileLod[] = { 7, 7, 5, 5 };
				terrainLod.BuildAabbLOD(lodTiles, camera.getPosition(), chunkWorldCoord[x][y], p - voxelizeExtends, p + voxelizeExtends, ctx, tileLod[i]);
			}
		}

	// Upload the combined tile list into this view's single instancing buffer.
	const UINT count = (UINT)lodTiles.size();
	const UINT dataSize = count * (UINT)sizeof(TileData);

	if (threadIndex == 0) // main camera
	{
		mesh.update(entity->geometry, count, lodTiles.data(), dataSize, updateCtx.frameIdx);
	}
	else if (threadIndex >= 1 && threadIndex <= 4) //shadow camera 1-4
	{
		UINT i = threadIndex - 1;
		shadowMesh[i].update(geometryViews.viewGeometries[threadIndex - 1], count, lodTiles.data(), dataSize, updateCtx.frameIdx);
	}
	else //voxelize camera 1-4
	{
		UINT i = threadIndex - 5;
		voxelizeMesh[i].update(geometryViews.viewGeometries[threadIndex - 1], count, lodTiles.data(), dataSize, updateCtx.frameIdx);

		if (i == 3) // shadowmap uses last cascade tiles
			voxelizeMesh[3].update(geometryViews.viewGeometries[threadIndex], count, lodTiles.data(), dataSize, updateCtx.frameIdx);
	}
}

void ProgressiveTerrain::waitForChunkUpdates()
{
	for (auto& work : chunkUpdateThreads)
	{
		WaitForSingleObject(work.eventFinish, INFINITE);
	}
}

UINT ProgressiveTerrain::getCenterHeightmapSrvIndex() const
{
	int ax = TerrainGridParams::wrapIndex(gridCenterChunk.x, GridsSize);
	int ay = TerrainGridParams::wrapIndex(gridCenterChunk.y, GridsSize);
	return terrainGridHeight[ax][ay].view.srvHeapIndex;
}

UINT ProgressiveTerrain::getHeightmapSrvIndex(XMINT2 worldChunk) const
{
	int ax = TerrainGridParams::wrapIndex(worldChunk.x, GridsSize);
	int ay = TerrainGridParams::wrapIndex(worldChunk.y, GridsSize);
	return terrainGridHeight[ax][ay].view.srvHeapIndex;
}

GpuTexture2D& ProgressiveTerrain::getHeightmap(XMINT2 worldChunk)
{
	int ax = TerrainGridParams::wrapIndex(worldChunk.x, GridsSize);
	int ay = TerrainGridParams::wrapIndex(worldChunk.y, GridsSize);
	return terrainGridHeight[ax][ay];
}

DirectX::SimpleMath::Vector3 ProgressiveTerrain::getHeightmapPosition(XMINT2 worldChunk) const
{
	return params.chunkWorldMin(chunkWorldCoord[worldChunk.x][worldChunk.y], params.tileSize);
}
