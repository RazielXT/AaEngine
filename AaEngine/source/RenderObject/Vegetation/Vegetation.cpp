#include "RenderObject/Vegetation/Vegetation.h"
#include "RenderObject/Terrain/ProgressiveTerrain.h"
#include "BufferHelpers.h"
#include "Scene/RenderWorld.h"
#include "Utils/Logger.h"
#include <algorithm>
#include <climits>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace
{
	struct VegetationInfo
	{
		Vector3 position;
		float rotation;
		float scale;
		float random;
		UINT typeId;
		UINT seed;
	};
	struct VegetationType
	{
		Vector3 boundsCenter;
		float boundsRadius;
		UINT meshBucketBase;
		UINT meshLodCount;
		UINT impostorBucket;
		UINT layerIndex;
		Vector4 meshDistances;
		float transitionStart;
		float transitionEnd;
		float fadeStart;
		float fadeEnd;
		float minScale;
		float maxScale;
		UINT voxelizationBucket = UINT_MAX;
		UINT padding{};
	};
	struct SubgroupMeta
	{
		INT counter{};
		INT minY = INT_MAX;
		INT maxY = INT_MIN;
		INT padding{};
		float worldMinX{};
		float worldMinZ{};
		float padding1{};
		float padding2{};
	};
	struct BucketRange { UINT offset, count, cursor, padding; };
	struct VisibleVegetation { UINT instanceIndex, fade; };
	static_assert(sizeof(VegetationInfo) == 32 && sizeof(VegetationType) == 80);
	static_assert(sizeof(SubgroupMeta) == 32 && sizeof(BucketRange) == 16 && sizeof(VisibleVegetation) == 8);
	static_assert(sizeof(VegetationFindComputeShader::Input) == 64 && sizeof(VegetationUpdateComputeShader::Input) == 128);
	constexpr UINT InvalidBucket = UINT_MAX;

	void require(bool valid, const std::string& message)
	{
		if (!valid)
		{
			Logger::logError("Vegetation: " + message);
			throw std::invalid_argument("Vegetation: " + message);
		}
	}

	bool validRange(VegetationDistanceRange range)
	{
		return std::isfinite(range.start) && std::isfinite(range.end) && range.start >= 0 && range.end > range.start;
	}

	std::string placementKey(const ShaderRef& ref)
	{
		std::string key = "vegetationPlacement:" + ref.file + ":" + ref.entry + ":" + ref.profile;
		for (const auto& [name, value] : ref.defines)
			key += ":" + name + "=" + value;
		return key;
	}

	void transition(ID3D12GraphicsCommandList* cmd, ID3D12Resource* resource,
		D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
	{
		auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(resource, before, after);
		cmd->ResourceBarrier(1, &barrier);
	}

	void uavBarrier(ID3D12GraphicsCommandList* cmd, ID3D12Resource* resource)
	{
		auto barrier = CD3DX12_RESOURCE_BARRIER::UAV(resource);
		cmd->ResourceBarrier(1, &barrier);
	}
}

void Vegetation::initialize(RenderSystem& renderSystem, GraphicsResources& resources, ResourceUploadBatch& batch)
{
	auto init = [&](ComputeShader& shader, const std::string& name, const ShaderRef& ref)
	{
		auto loaded = resources.shaders.getShader(name, ShaderType::Compute, ref);
		require(loaded && loaded->blob, "could not compile " + name);
		shader.init(*renderSystem.core.device, *loaded);
	};
	init(countCS, "vegetationCountCS", { "terrain/vegetation/vegetationUpdateCS.hlsl", "main", "cs_6_6" });
	init(scatterCS, "vegetationScatterCS", { "terrain/vegetation/vegetationUpdateCS.hlsl", "main", "cs_6_6", { { "SCATTER_PASS", "1" } } });
	init(clearBucketsCS, "vegetationClearBucketsCS", { "terrain/vegetation/vegetationBucketsCS.hlsl", "main", "cs_6_6", { { "CLEAR_PASS", "1" } } });
	init(prefixCS, "vegetationPrefixCS", { "terrain/vegetation/vegetationBucketsCS.hlsl", "main", "cs_6_6" });

	noiseTexture = resources.textures.loadFile(*renderSystem.core.device, batch, "perlinNoiseLow.dds");
	require(noiseTexture != nullptr, "could not load placement noise");
	resources.descriptors.createTextureView(*noiseTexture);
	const uint16_t indices[] = { 0, 1, 2, 2, 1, 3 };
	require(SUCCEEDED(CreateStaticBuffer(renderSystem.core.device, batch, indices, _countof(indices),
		D3D12_RESOURCE_STATE_INDEX_BUFFER, &indexBuffer)), "could not create billboard indices");

	D3D12_INDIRECT_ARGUMENT_DESC argument{};
	argument.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED;
	D3D12_COMMAND_SIGNATURE_DESC signature{};
	signature.pArgumentDescs = &argument;
	signature.NumArgumentDescs = 1;
	signature.ByteStride = sizeof(D3D12_DRAW_INDEXED_ARGUMENTS);
	require(SUCCEEDED(renderSystem.core.device->CreateCommandSignature(&signature, nullptr, IID_PPV_ARGS(&commandSignature))),
		"could not create draw signature");

	std::vector<SubgroupMeta> metadata(SubgroupCount);
	require(SUCCEEDED(CreateStaticBuffer(renderSystem.core.device, batch, metadata,
		D3D12_RESOURCE_STATE_COPY_SOURCE, &defaultMetaBuffer)), "could not create metadata reset buffer");
}

void Vegetation::setLayers(std::vector<VegetationLayerDefinition> value)
{
	require(entities.empty(), "detach before replacing layer definitions");
	definitions = std::move(value);
}

void Vegetation::enableUpdating(bool enabled)
{
	updatingEnabled = enabled;
}

void Vegetation::clear()
{
	for (auto& row : tiles)
		for (auto& tile : row)
			tile = {};
	entities.clear();
	draws.clear();
	layers.clear();
	infoBuffer.Reset();
	typeBuffer.Reset();
	subgroupMetaBuffer.Reset();
	commandBuffer.Reset();
	commandInfoBuffer.Reset();
	bucketRanges.Reset();
	for (auto& visible : visibleBuffer)
		visible.Reset();
	bucketCount = typeCount = subgroupCount = 0;
	boundsPadding = maxDistance = 0;
	placementReady = false;
}

void Vegetation::detach(RenderWorld& world)
{
	for (auto* entity : entities)
		world.removeEntity(entity);
	clear();
}

void Vegetation::createChunks(RenderWorld& world, RenderSystem& renderSystem, GraphicsResources& resources,
	ResourceUploadBatch& batch, const ProgressiveTerrain& terrain)
{
	require(entities.empty() && layers.empty(), "vegetation grid is already created");
	if (definitions.empty())
		return;
	require(commandSignature != nullptr, "initialize before creating layers");
	require(definitions.size() <= std::numeric_limits<UINT>::max() / (MaxTotalItems * sizeof(VegetationInfo)),
		"placement capacity exceeds the buffer size limit");
	require(definitions.size() <= D3D12_CS_DISPATCH_MAX_THREAD_GROUPS_PER_DIMENSION / TotalSubgroups,
		"placement layers exceed the culling dispatch limit");
	const float chunkSize = terrain.params.tileSize / ChunksPerTerrainTile;
	const float guaranteedReach = (VegGridSize * 0.5f - 0.5f) * chunkSize;
	std::vector<VegetationType> types;
	std::vector<XMUINT2> commandInfo;
	for (UINT layerIndex = 0; layerIndex < definitions.size(); ++layerIndex)
	{
		const auto& definition = definitions[layerIndex];
		require(!definition.types.empty(), "layer " + definition.name + " has no types");
		Layer layer;
		layer.typeBase = static_cast<UINT>(types.size());
		layer.typeCount = static_cast<UINT>(definition.types.size());
		layer.placement = std::make_unique<VegetationFindComputeShader>();
		auto shader = resources.shaders.getShader(placementKey(definition.placementShader), ShaderType::Compute, definition.placementShader);
		require(shader && shader->blob, "could not compile placement for " + definition.name);
		layer.placement->init(*renderSystem.core.device, *shader);
		layers.push_back(std::move(layer));

		for (const auto& definitionType : definition.types)
		{
			const auto& name = definitionType.name;
			require(!definitionType.meshLods.empty() || definitionType.impostor, name + " has no representations");
			require(definitionType.meshLods.size() <= MaxMeshLods, name + " exceeds four mesh LODs");
			require(validRange(definitionType.fadeOut), name + " has an invalid fade interval");
			require(std::isfinite(definitionType.minScale) && std::isfinite(definitionType.maxScale)
				&& definitionType.minScale > 0 && definitionType.maxScale >= definitionType.minScale, name + " has invalid scales");
			VegetationType type{};
			type.meshBucketBase = bucketCount;
			type.meshLodCount = static_cast<UINT>(definitionType.meshLods.size());
			type.impostorBucket = InvalidBucket;
			type.layerIndex = layerIndex;
			type.fadeStart = definitionType.fadeOut.start;
			type.fadeEnd = definitionType.fadeOut.end;
			type.minScale = definitionType.minScale;
			type.maxScale = definitionType.maxScale;
			float distances[MaxMeshLods]{};
			BoundingBox bounds{};
			bool hasBounds = false;
			auto mergeBounds = [&](const BoundingBox& value)
			{
				if (hasBounds)
					BoundingBox::CreateMerged(bounds, bounds, value);
				else
					bounds = value;
				hasBounds = true;
			};
			auto addPart = [&](const VegetationMeshPart& part, bool voxelization)
			{
				require(part.model && part.material && part.model->indexCount, name + " has an invalid mesh part");
				const auto& tr = part.transform;
				const auto& scale = tr.scale;
				require(std::isfinite(scale.x) && std::isfinite(scale.y) && std::isfinite(scale.z)
					&& scale.x > 0 && scale.y > 0 && scale.z > 0, name + " has an invalid part scale");
				require(std::isfinite(tr.position.x) && std::isfinite(tr.position.y) && std::isfinite(tr.position.z)
					&& std::isfinite(tr.orientation.LengthSquared()) && std::abs(tr.orientation.LengthSquared() - 1) < 0.001f,
					name + " has an invalid part transform");
				BoundingBox partBounds;
				part.model->bbox.Transform(partBounds, tr.createWorldMatrix());
				mergeBounds(partBounds);
				auto draw = std::make_unique<Draw>();
				draw->bucket = bucketCount;
				draw->part = &part;
				draw->voxelization = voxelization;
				commandInfo.push_back({ bucketCount, part.model->indexCount });
				draws.push_back(std::move(draw));
			};
			float previousDistance = -1;
			for (UINT lodIndex = 0; lodIndex < type.meshLodCount; ++lodIndex)
			{
				const auto& lod = definitionType.meshLods[lodIndex];
				require(std::isfinite(lod.fromDistance) && lod.fromDistance > previousDistance
					&& (lodIndex != 0 || lod.fromDistance == 0) && lod.fromDistance < type.fadeEnd,
					name + " has invalid mesh LOD distances");
				require(!lod.parts.empty(), name + " has an empty mesh LOD");
				distances[lodIndex] = previousDistance = lod.fromDistance;
				for (const auto& part : lod.parts)
					addPart(part, false);
				++bucketCount;
			}
			type.meshDistances = { distances[0], distances[1], distances[2], distances[3] };
			if (definitionType.impostor)
			{
				const auto& impostor = *definitionType.impostor;
				require(impostor.material && std::isfinite(impostor.size) && impostor.size > 0
					&& std::isfinite(impostor.gridSize) && impostor.gridSize >= 2
					&& std::isfinite(impostor.depthScale) && impostor.depthScale >= 0
					&& std::isfinite(impostor.tileBorder) && impostor.tileBorder >= 0 && impostor.tileBorder < 0.5f
					&& std::isfinite(impostor.getQuadSize())
					&& std::isfinite(impostor.center.x) && std::isfinite(impostor.center.y) && std::isfinite(impostor.center.z),
					name + " has invalid impostor capture data");
				if (type.meshLodCount)
				{
					require(validRange(impostor.transition) && impostor.transition.start >= previousDistance
						&& impostor.transition.end <= type.fadeStart, name + " has an invalid impostor transition");
					type.transitionStart = impostor.transition.start;
					type.transitionEnd = impostor.transition.end;
				}
				type.impostorBucket = bucketCount;
				float radius = impostor.getQuadSize() * std::sqrt(0.5f);
				mergeBounds({ impostor.center, { radius, radius, radius } });
				auto draw = std::make_unique<Draw>();
				draw->bucket = bucketCount++;
				draw->impostor = &impostor;
				commandInfo.push_back({ draw->bucket, 6 });
				draws.push_back(std::move(draw));
			}
			if (!definitionType.voxelizationParts.empty())
			{
				type.voxelizationBucket = bucketCount;
				for (const auto& part : definitionType.voxelizationParts)
					addPart(part, true);
				++bucketCount;
			}
			type.boundsCenter = bounds.Center;
			type.boundsRadius = Vector3(bounds.Extents).Length();
			float padding = (Vector3(bounds.Center).Length() + type.boundsRadius) * type.maxScale;
			//require(std::isfinite(padding) && type.fadeEnd + padding < guaranteedReach,
			//	name + " fades beyond guaranteed resident grid coverage");
			boundsPadding = std::max(boundsPadding, padding);
			maxDistance = std::max(maxDistance, type.fadeEnd);
			types.push_back(type);
		}
	}
	require(bucketCount <= 256, "too many render buckets (maximum 256)");
	typeCount = static_cast<UINT>(types.size());
	subgroupCount = TotalSubgroups * static_cast<UINT>(layers.size());
	UINT capacity = MaxTotalItems * static_cast<UINT>(layers.size());
	auto buffer = [&](UINT bytes, const std::string& name)
	{
		auto value = resources.shaderBuffers.CreateStructuredBuffer(bytes, name, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
		require(value != nullptr, "could not allocate " + name);
		return value;
	};
	infoBuffer = buffer(sizeof(VegetationInfo) * capacity, "VegetationInstances");
	subgroupMetaBuffer = buffer(sizeof(SubgroupMeta) * subgroupCount, "VegetationSubgroups");
	bucketRanges = buffer(sizeof(BucketRange) * bucketCount * ViewCount, "VegetationBucketRanges");
	const bool hasVoxelization = std::any_of(draws.begin(), draws.end(), [](const auto& draw) { return draw->voxelization; });
	for (UINT v = 0; v < (hasVoxelization ? ViewCount : SceneViewCount); ++v)
		visibleBuffer[v] = buffer(sizeof(VisibleVegetation) * capacity * (v == VoxelizationView ? 1 : 2),
			"VegetationVisible" + std::to_string(v));
	require(SUCCEEDED(CreateStaticBuffer(renderSystem.core.device, batch, types,
		D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, &typeBuffer)), "could not upload types");
	require(SUCCEEDED(CreateStaticBuffer(renderSystem.core.device, batch, commandInfo,
		D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, &commandInfoBuffer)), "could not upload command metadata");
	std::vector<D3D12_DRAW_INDEXED_ARGUMENTS> commands(draws.size() * ViewCount);
	for (UINT v = 0; v < ViewCount; ++v)
		for (UINT d = 0; d < draws.size(); ++d)
			commands[v * draws.size() + d].IndexCountPerInstance = commandInfo[d].y;
	require(SUCCEEDED(CreateStaticBuffer(renderSystem.core.device, batch, commands,
		D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT, &commandBuffer, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS)),
		"could not create indirect commands");

	gridCenterChunk = terrain.params.gridCenterAt(Vector3::Zero, chunkSize, VegGridSize);
	const int half = VegGridSize / 2;
	for (int x = 0; x < VegGridSize; ++x)
		for (int y = 0; y < VegGridSize; ++y)
		{
			XMINT2 coord{ gridCenterChunk.x + x - half, gridCenterChunk.y + y - half };
			auto& tile = tiles[TerrainGridParams::wrapIndex(coord.x, VegGridSize)][TerrainGridParams::wrapIndex(coord.y, VegGridSize)];
			tile = { coord, true };
		}
	for (UINT d = 0; d < draws.size(); ++d)
	{
		auto& draw = *draws[d];
		auto* entity = world.createEntity();
		entities.push_back(entity);
		entity->material = draw.part ? draw.part->material : draw.impostor->material;
		auto& geometry = entity->geometry;
		if (draw.part)
		{
			geometry.fromModel(*draw.part->model);
			const auto& tr = draw.part->transform;
			entity->Material().setParam("MeshScale", tr.scale);
			entity->Material().setParam("MeshRotation", Vector4(tr.orientation.x, tr.orientation.y, tr.orientation.z, tr.orientation.w));
			entity->Material().setParam("MeshPosition", tr.position);
		}
		else
		{
			geometry.indexCount = 6;
			geometry.indexBufferView = { indexBuffer->GetGPUVirtualAddress(), 6 * sizeof(uint16_t), DXGI_FORMAT_R16_UINT };
			entity->Material().setParam("ImpostorCenter", draw.impostor->center);
			entity->Material().setParam("ImpostorSize", draw.impostor->getQuadSize());
			entity->Material().setParam("ImpostorGridSize", draw.impostor->gridSize);
			entity->Material().setParam("ImpostorDepthScale", draw.impostor->depthScale);
			for (UINT v = 1; v < SceneViewCount; ++v)
				entity->Material().setParam("ImpostorParallelView", UINT(1), static_cast<RenderViewId>(v));
		}
		geometry.type = EntityGeometry::Indirect;
		geometry.geometryCustomBuffer = infoBuffer->GetGPUVirtualAddress();
		const UINT defaultView = draw.voxelization ? VoxelizationView : 0;
		geometry.geometryRedirectBuffer = visibleBuffer[defaultView]->GetGPUVirtualAddress();
		for (UINT v = 0; v < SceneViewCount; ++v)
		{
			auto& indirect = draw.indirect[v];
			indirect.commandSignature = commandSignature;
			indirect.commandBuffer = commandBuffer;
			indirect.maxCommands = 1;
			indirect.commandBufferOffset = static_cast<UINT>((v * draws.size() + d) * sizeof(D3D12_DRAW_INDEXED_ARGUMENTS));
			if (v == 0)
				geometry.source = &indirect;
			else
			{
				auto& view = draw.views.viewGeometries[v - 1];
				view = geometry;
				view.source = &indirect;
				view.geometryRedirectBuffer = visibleBuffer[v]->GetGPUVirtualAddress();
			}
			entity->Material().setParam("BucketRangeIndex", v * bucketCount + draw.bucket, static_cast<RenderViewId>(v));
		}
		if (draw.voxelization)
		{
			auto& indirect = draw.indirect[VoxelizationView];
			indirect.commandSignature = commandSignature;
			indirect.commandBuffer = commandBuffer;
			indirect.maxCommands = 1;
			indirect.commandBufferOffset = static_cast<UINT>((VoxelizationView * draws.size() + d) * sizeof(D3D12_DRAW_INDEXED_ARGUMENTS));
			geometry.source = &indirect;
			entity->Material().setParam("BucketRangeIndex", VoxelizationView * bucketCount + draw.bucket);
			entity->setFlag(RenderObjectFlag::VoxelizationOnly);
		}
		else
		{
			geometry.viewVariants = &draw.views.variants;
			entity->setFlag(RenderObjectFlag::NoVoxelization);
		}
		const float gridHalf = chunkSize * VegGridSize * 0.5f;
		const float heightHalf = terrain.params.tileHeight * 0.5f;
		entity->setBoundingBox({ { gridHalf, heightHalf, gridHalf },
			{ gridHalf + boundsPadding, heightHalf + boundsPadding, gridHalf + boundsPadding } });
	}
	updateEntityPositions(terrain.params, chunkSize);
}

void Vegetation::updateEntityPositions(const TerrainGridParams& params, float chunkSize)
{
	XMINT2 minCoord{ gridCenterChunk.x - static_cast<int>(VegGridSize / 2), gridCenterChunk.y - static_cast<int>(VegGridSize / 2) };
	for (auto* entity : entities)
		entity->setPosition(params.chunkWorldMin(minCoord, chunkSize));
}

void Vegetation::regenerateDirtyTiles(ID3D12GraphicsCommandList* cmd, const ProgressiveTerrain& terrain)
{
	struct DirtyTile { VegetationTile* tile; UINT chunk; };
	std::vector<DirtyTile> dirty;
	for (UINT x = 0; x < VegGridSize; ++x)
		for (UINT y = 0; y < VegGridSize; ++y)
			if (tiles[x][y].dirty)
				dirty.push_back({ &tiles[x][y], x * VegGridSize + y });
	if (dirty.empty())
		return;
	transition(cmd, subgroupMetaBuffer.Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
	for (UINT l = 0; l < layers.size(); ++l)
		for (const auto& d : dirty)
			cmd->CopyBufferRegion(subgroupMetaBuffer.Get(), UINT64(l * TotalSubgroups + d.chunk * SubgroupCount) * sizeof(SubgroupMeta),
				defaultMetaBuffer.Get(), 0, sizeof(SubgroupMeta) * SubgroupCount);
	transition(cmd, subgroupMetaBuffer.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	transition(cmd, infoBuffer.Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	const auto& params = terrain.params;
	const float chunkSize = params.tileSize / ChunksPerTerrainTile;
	const float uvScale = 1.0f / ChunksPerTerrainTile;
	for (auto& d : dirty)
	{
		auto coord = d.tile->worldCoord;
		XMINT2 terrainChunk{ static_cast<int>(std::floor(float(coord.x) / ChunksPerTerrainTile)),
			static_cast<int>(std::floor(float(coord.y) / ChunksPerTerrainTile)) };
		auto worldMin = params.chunkWorldMin(coord, chunkSize);
		VegetationFindComputeShader::Input input{};
		input.terrainTexture = terrain.getHeightmapSrvIndex(terrainChunk);
		input.terrainHeight = params.tileHeight;
		input.terrainOffset = { worldMin.x + chunkSize * 0.5f, worldMin.z + chunkSize * 0.5f };
		input.chunkWorldSize = { chunkSize, chunkSize };
		input.subUvOffset = { TerrainGridParams::wrapIndex(coord.x, ChunksPerTerrainTile) * uvScale,
			TerrainGridParams::wrapIndex(coord.y, ChunksPerTerrainTile) * uvScale };
		input.subUvScale = { uvScale, uvScale };
		input.noiseTexture = noiseTexture->srvHeapIndex;
		input.terrainWorldSize = params.tileSize;
		for (UINT l = 0; l < layers.size(); ++l)
		{
			input.subgroupBase = l * TotalSubgroups + d.chunk * SubgroupCount;
			input.typeBase = layers[l].typeBase;
			input.typeCount = layers[l].typeCount;
			input.seed = definitions[l].seed;
			layers[l].placement->dispatch(cmd, input, typeBuffer.Get(), infoBuffer.Get(), subgroupMetaBuffer.Get());
		}
		d.tile->dirty = false;
	}
	uavBarrier(cmd, infoBuffer.Get());
	uavBarrier(cmd, subgroupMetaBuffer.Get());
	transition(cmd, infoBuffer.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
	transition(cmd, subgroupMetaBuffer.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
}

void Vegetation::update(ID3D12GraphicsCommandList* cmd, const Vector3& cameraPos, const ProgressiveTerrain& terrain)
{
	if (!updatingEnabled || entities.empty())
		return;
	float chunkSize = terrain.params.tileSize / ChunksPerTerrainTile;
	auto cameraChunk = terrain.params.gridCenterAt(cameraPos, chunkSize, VegGridSize);
	if (cameraChunk.x != gridCenterChunk.x || cameraChunk.y != gridCenterChunk.y)
	{
		gridCenterChunk = cameraChunk;
		for (int x = 0; x < VegGridSize; ++x)
			for (int y = 0; y < VegGridSize; ++y)
			{
				XMINT2 desired{ gridCenterChunk.x + x - static_cast<int>(VegGridSize / 2), gridCenterChunk.y + y - static_cast<int>(VegGridSize / 2) };
				auto& tile = tiles[TerrainGridParams::wrapIndex(desired.x, VegGridSize)][TerrainGridParams::wrapIndex(desired.y, VegGridSize)];
				if (tile.worldCoord.x != desired.x || tile.worldCoord.y != desired.y)
					tile = { desired, true };
			}
		updateEntityPositions(terrain.params, chunkSize);
	}
	regenerateDirtyTiles(cmd, terrain);
	placementReady = true;
}

void Vegetation::notifyPlacementConsumers(ID3D12GraphicsCommandList* cmd, const ProgressiveTerrain& terrain) const
{
	if (postUpdateCallback && placementReady && infoBuffer && subgroupMetaBuffer)
		postUpdateCallback(cmd, { infoBuffer.Get(), subgroupMetaBuffer.Get(), subgroupCount,
			terrain.params.tileSize / ChunksPerTerrainTile });
}

void Vegetation::updateCulling(ID3D12GraphicsCommandList* cmd, const Camera& cullCamera, const Camera& distanceCamera,
	const ProgressiveTerrain& terrain, UINT viewIndex)
{
	if (entities.empty())
		return;
	require(viewIndex < ViewCount, "invalid culling view");
	if (!visibleBuffer[viewIndex])
		return;
	CommandsMarker marker(cmd, "Vegetation culling", PixColor::ForestGreen);
	VegetationUpdateComputeShader::Input input{};
	cullCamera.extractFrustumPlanes(input.frustumPlanes);
	input.cameraPosition = distanceCamera.getPosition();
	input.chunkSize = terrain.params.tileSize / ChunksPerTerrainTile;
	input.boundsPadding = boundsPadding;
	input.maxDistance = maxDistance;
	input.typeCount = typeCount;
	input.viewMode = viewIndex == VoxelizationView ? 1 : viewIndex == RenderViewId_ShadowCascade3 ? 2 : 0;
	auto ranges = bucketRanges->GetGPUVirtualAddress() + UINT64(viewIndex) * bucketCount * sizeof(BucketRange);
	auto commands = commandBuffer->GetGPUVirtualAddress() + UINT64(viewIndex) * draws.size() * sizeof(D3D12_DRAW_INDEXED_ARGUMENTS);
	transition(cmd, bucketRanges.Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	transition(cmd, commandBuffer.Get(), D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	transition(cmd, visibleBuffer[viewIndex].Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	clearBucketsCS.dispatch(cmd, bucketCount, 0, nullptr, ranges, 0, true);
	uavBarrier(cmd, bucketRanges.Get());
	countCS.dispatch(cmd, input, infoBuffer.Get(), subgroupMetaBuffer.Get(), typeBuffer.Get(), ranges, nullptr, subgroupCount);
	uavBarrier(cmd, bucketRanges.Get());
	prefixCS.dispatch(cmd, bucketCount, static_cast<UINT>(draws.size()), commandInfoBuffer.Get(), ranges, commands, false);
	uavBarrier(cmd, bucketRanges.Get());
	scatterCS.dispatch(cmd, input, infoBuffer.Get(), subgroupMetaBuffer.Get(), typeBuffer.Get(), ranges, visibleBuffer[viewIndex].Get(), subgroupCount);
	transition(cmd, visibleBuffer[viewIndex].Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
	transition(cmd, bucketRanges.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
	transition(cmd, commandBuffer.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
}

void VegetationFindComputeShader::dispatch(ID3D12GraphicsCommandList* cmd, const Input& input, ID3D12Resource* types,
	ID3D12Resource* instances, ID3D12Resource* metadata)
{
	const auto& desc = csShader->desc;
	require(desc.cbuffers.size() == 1 && desc.cbuffers[0].Slot == 0 && desc.cbuffers[0].Size == sizeof(Input)
		&& desc.structuredBuffers.size() <= 1 && (desc.structuredBuffers.empty() || desc.structuredBuffers[0].Slot == 0)
		&& desc.rwStructuredBuffers.size() == 2 && desc.rwStructuredBuffers[0].Slot == 0 && desc.rwStructuredBuffers[1].Slot == 1
		&& desc.textures.empty() && desc.uavs.empty(), "placement shader does not match the placement binding contract");
	const UINT typeBufferCount = static_cast<UINT>(desc.structuredBuffers.size());
	cmd->SetPipelineState(pipelineState.Get());
	cmd->SetComputeRootSignature(signature);
	cmd->SetComputeRoot32BitConstants(0, sizeof(input) / sizeof(UINT), &input, 0);
	if (typeBufferCount)
		cmd->SetComputeRootShaderResourceView(1, types->GetGPUVirtualAddress());
	cmd->SetComputeRootUnorderedAccessView(1 + typeBufferCount, instances->GetGPUVirtualAddress());
	cmd->SetComputeRootUnorderedAccessView(2 + typeBufferCount, metadata->GetGPUVirtualAddress());
	cmd->Dispatch(4, 4, 1);
}

void VegetationUpdateComputeShader::dispatch(ID3D12GraphicsCommandList* cmd, const Input& input, ID3D12Resource* instances,
	ID3D12Resource* metadata, ID3D12Resource* types, D3D12_GPU_VIRTUAL_ADDRESS ranges, ID3D12Resource* visible, UINT subgroupCount)
{
	cmd->SetPipelineState(pipelineState.Get());
	cmd->SetComputeRootSignature(signature);
	cmd->SetComputeRoot32BitConstants(0, sizeof(input) / sizeof(UINT), &input, 0);
	cmd->SetComputeRootShaderResourceView(1, instances->GetGPUVirtualAddress());
	cmd->SetComputeRootShaderResourceView(2, metadata->GetGPUVirtualAddress());
	cmd->SetComputeRootShaderResourceView(3, types->GetGPUVirtualAddress());
	cmd->SetComputeRootUnorderedAccessView(4, ranges);
	if (visible)
		cmd->SetComputeRootUnorderedAccessView(5, visible->GetGPUVirtualAddress());
	cmd->Dispatch(subgroupCount, 1, 1);
}

void VegetationBucketsComputeShader::dispatch(ID3D12GraphicsCommandList* cmd, UINT bucketCount, UINT commandCount,
	ID3D12Resource* commandInfo, D3D12_GPU_VIRTUAL_ADDRESS ranges, D3D12_GPU_VIRTUAL_ADDRESS commands, bool clear)
{
	cmd->SetPipelineState(pipelineState.Get());
	cmd->SetComputeRootSignature(signature);
	UINT input[2]{ bucketCount, commandCount };
	cmd->SetComputeRoot32BitConstants(0, 2, input, 0);
	if (clear)
		cmd->SetComputeRootUnorderedAccessView(1, ranges);
	else
	{
		cmd->SetComputeRootShaderResourceView(1, commandInfo->GetGPUVirtualAddress());
		cmd->SetComputeRootUnorderedAccessView(2, ranges);
		cmd->SetComputeRootUnorderedAccessView(3, commands);
	}
	cmd->Dispatch(clear ? (bucketCount + 63) / 64 : 1, 1, 1);
}
