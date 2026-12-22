#include "WaterSystem.h"
#include "Managers/EntityRenderManager.h"
#include "FrameCompositor/RenderContext.h"
#include "RenderObject/WaterSim/WaterSim.h"
#include "RenderObject/Terrain/ProgressiveTerrain.h"
#include "ResourceUploadBatch.h"
#include "Utils/Logger.h"
#include <cmath>

WaterSystem::WaterSystem(ECS::Scene& s, EntityRenderManager& manager,
	RenderWorld& world, RenderServices& services, WaterSim& waterSim,
	RenderSystem& renderer, GraphicsResources& graphics, ProgressiveTerrain& terrainSystem)
	: scene(s), renderManager(manager), renderWorld(world), renderServices(services), water(waterSim),
	renderSystem(renderer), resources(graphics), terrain(terrainSystem)
{
	removedSubscription = scene.Events<ECS::WaterComponent>().SubscribeRemoved(
		[this](ECS::Entity removedEntity, ECS::WaterComponent&)
		{
			if (removedEntity != entity)
				return;

			renderSystem.core.WaitForAllFrames();
			if (auto* renderEntity = water.getRenderEntity())
				renderManager.unbindRenderObject(renderEntity->getGlobalId());
			water.detach(renderWorld);

			resources.descriptors.removeTextureView(initialHeightTexture);
			initialHeightTexture.texture.Reset();
			awaitingTerrainCoverage = false;
			entity = {};
		});
	changedSubscription = scene.Events<ECS::WaterComponent>().SubscribeChanged(
		[this](ECS::Entity changedEntity, ECS::WaterComponent& component)
		{
			if (changedEntity == entity)
				apply(component);
		});
	transformSubscription = scene.Events<ECS::TransformComponent>().SubscribeChanged(
		[this](ECS::Entity changedEntity, ECS::TransformComponent& component)
		{
			if (changedEntity != entity)
				return;
			component.transformation.scale.y = 1.0f;
			if (!updatePlane(component.transformation))
				component.transformation = acceptedTransformation;
		});
}

WaterSystem::~WaterSystem()
{
	scene.Events<ECS::WaterComponent>().Unsubscribe(removedSubscription);
	scene.Events<ECS::WaterComponent>().Unsubscribe(changedSubscription);
	scene.Events<ECS::TransformComponent>().Unsubscribe(transformSubscription);
	resources.descriptors.removeTextureView(initialHeightTexture);
	if (terrainHeightmap.view.srvHandle.ptr)
		resources.descriptors.removeTextureView(terrainHeightmap);
	if (terrainHeightmap.view.uavHandle.ptr)
		resources.descriptors.removeUAV(terrainHeightmap);
}

bool WaterSystem::isValidGeometry(const ObjectTransformation& t) const
{
	const float tile = terrain.params.tileSize;
	if (!terrain.getRenderEntity() || tile <= 0.0f || terrain.params.tileHeight <= 0.0f ||
		!std::isfinite(t.position.x) || !std::isfinite(t.position.y) || !std::isfinite(t.position.z) ||
		!std::isfinite((t.position.y - terrain.params.tileCenterOffset.y) * (50.0f / terrain.params.tileHeight)) ||
		!std::isfinite(t.scale.x) || !std::isfinite(t.scale.z) || !std::isfinite(t.orientation.w) ||
		t.scale.x < 1.0f || t.scale.z < 1.0f || t.scale.x > tile || t.scale.z > tile ||
		!std::isfinite(t.orientation.x) || !std::isfinite(t.orientation.y) || !std::isfinite(t.orientation.z) ||
		std::abs(t.orientation.x) > 0.0001f || std::abs(t.orientation.y) > 0.0001f ||
		std::abs(t.orientation.z) > 0.0001f || std::abs(std::abs(t.orientation.w) - 1.0f) > 0.0001f)
		return false;
	return true;
}

bool WaterSystem::isValidPlane(const ObjectTransformation& t) const
{
	if (!isValidGeometry(t))
		return false;
	const float tile = terrain.params.tileSize;
	const auto gridMin = terrain.getResidentWorldMin();
	const float extent = tile * ProgressiveTerrain::GridsSize;
	const float padding = 32.0f / (WaterSim::HeightmapSize - 64.0f);
	const float halfX = t.scale.x * (0.5f + padding);
	const float halfZ = t.scale.z * (0.5f + padding);
	return t.position.x - halfX >= gridMin.x && t.position.x + halfX <= gridMin.x + extent &&
		t.position.z - halfZ >= gridMin.y && t.position.z + halfZ <= gridMin.y + extent;
}

ECS::Entity WaterSystem::create(const ObjectTransformation& t, bool requireResidentTerrain)
{
	const bool resident = isValidPlane(t);
	if (!isValidGeometry(t) || (requireResidentTerrain && !resident))
	{
		Logger::logWarning("Water plane must fit within resident terrain and be between 1 and one terrain tile in size");
		return {};
	}
	if (!terrainHeightmap.texture)
	{
		terrainHeightmap.InitUAV(renderSystem.core.device, WaterSim::HeightmapSize, WaterSim::HeightmapSize,
			DXGI_FORMAT_R16_UNORM, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
		if (!terrainHeightmap.texture)
		{
			Logger::logError("Failed to allocate water terrain heightmap");
			return {};
		}
		terrainHeightmap.SetName("WaterTerrainHeightmap");
		resources.descriptors.createUAVView(terrainHeightmap);
		resources.descriptors.createTextureView(terrainHeightmap);
	}

	const Vector2 size{ t.scale.x, t.scale.z };
	const Vector3 origin{ t.position.x - size.x * 0.5f, terrain.params.tileCenterOffset.y,
		t.position.z - size.y * 0.5f };
	const float padding = 32.0f / (WaterSim::HeightmapSize - 64.0f);
	const Vector2 min{ origin.x - size.x * padding, origin.z - size.y * padding };
	if (!terrain.scheduleHeightmap(renderSystem, terrainHeightmap, min, size * (1.0f + 2.0f * padding)))
		return {};

	detach();
	water.initializeTarget(renderSystem, terrainHeightmap, renderWorld, size, origin);
	if (!water.getRenderEntity())
		return {};
	water.configureTarget(size, origin, terrain.params.tileHeight, t.position.y);
	entity = renderManager.create("Water", t);
	acceptedTransformation = t;
	awaitingTerrainCoverage = true;
	auto& component = scene.AddComponent(entity, ECS::WaterComponent{});
	apply(component);
	applyInitialHeight(component, t.position.y);
	renderServices.provide(water);
	renderManager.bindRenderObject(entity, *water.getRenderEntity(), "Water Surface",
		ECS::RenderBindingOwnership::External, false);
	return entity;
}

void WaterSystem::update(Vector3 cameraPosition)
{
	if (!awaitingTerrainCoverage || !scene.IsAlive(entity) || terrain.params.tileSize <= 0.0f)
		return;
	const auto center = terrain.getResidentGridCenter();
	const auto nextCenter = terrain.params.gridCenterAt(cameraPosition, terrain.params.tileSize, ProgressiveTerrain::GridsSize);
	if (terrain.updateLod && (center.x != nextCenter.x || center.y != nextCenter.y))
		return;
	if (isValidPlane(acceptedTransformation))
	{
		if (updatePlane(acceptedTransformation))
			awaitingTerrainCoverage = false;
	}
}

bool WaterSystem::updatePlane(const ObjectTransformation& t)
{
	if (!isValidPlane(t))
	{
		Logger::logWarning("Water plane must remain horizontal and within resident terrain");
		return false;
	}
	if (const auto* component = scene.GetComponent<ECS::WaterComponent>(entity);
		component && !component->heightTexture.empty())
	{
		const float base = terrain.params.tileCenterOffset.y;
		const float scale = 50.0f / terrain.params.tileHeight;
		if (!std::isfinite((t.position.y + component->minimumHeightOffset - base) * scale) ||
			!std::isfinite((t.position.y + component->maximumHeightOffset - base) * scale))
		{
			Logger::logWarning("Water height range is not finite at this level");
			return false;
		}
	}
	const Vector2 size{ t.scale.x, t.scale.z };
	const Vector3 origin{ t.position.x - size.x * 0.5f, terrain.params.tileCenterOffset.y,
		t.position.z - size.y * 0.5f };
	const float padding = 32.0f / (WaterSim::HeightmapSize - 64.0f);
	if (!terrain.scheduleHeightmap(renderSystem, terrainHeightmap,
		{ origin.x - size.x * padding, origin.z - size.y * padding }, size * (1.0f + 2.0f * padding)))
		return false;
	water.configureTarget(size, origin, terrain.params.tileHeight, t.position.y);
	acceptedTransformation = t;
	if (auto* component = scene.GetComponent<ECS::WaterComponent>(entity))
		applyInitialHeight(*component, t.position.y);
	return true;
}

void WaterSystem::applyInitialHeight(const ECS::WaterComponent& component, float level)
{
	const float scale = 50.0f / terrain.params.tileHeight;
	const float base = terrain.params.tileCenterOffset.y;
	if (component.heightTexture.empty())
		water.setInitialWaterLevel(renderSystem, (level - base) * scale);
	else
		water.setInitialWaterHeightMap(renderSystem, initialHeightTexture,
			(level + component.minimumHeightOffset - base) * scale,
			(level + component.maximumHeightOffset - base) * scale);
}

bool WaterSystem::setHeightTexture(const std::string& path)
{
	auto* component = scene.GetComponent<ECS::WaterComponent>(entity);
	if (!component)
		return false;

	FileTexture next;
	if (!path.empty())
	{
		DirectX::ResourceUploadBatch batch(renderSystem.core.device);
		batch.Begin();
		ID3D12Resource* resource = nullptr;
		const HRESULT result = LoadTextureFromFile(batch, *renderSystem.core.device, path, &resource);
		if (SUCCEEDED(result) && resource)
		{
			next.texture.Attach(resource);
			batch.Transition(resource, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
				D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
		}
		batch.End(renderSystem.core.commandQueue).wait();
		if (!next.texture)
		{
			if (SUCCEEDED(result))
				Logger::logError("Water initialization texture did not produce a resource: " + path);
			return false;
		}
		const auto desc = next.texture->GetDesc();
		if (desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.DepthOrArraySize != 1)
		{
			Logger::logError("Water initialization requires a single 2D grayscale texture");
			return false;
		}
		switch (desc.Format)
		{
		case DXGI_FORMAT_R8_UNORM:
		case DXGI_FORMAT_R16_UNORM:
		case DXGI_FORMAT_R16_FLOAT:
		case DXGI_FORMAT_R32_FLOAT:
		case DXGI_FORMAT_R8G8_UNORM:
		case DXGI_FORMAT_R16G16_UNORM:
		case DXGI_FORMAT_R16G16_FLOAT:
		case DXGI_FORMAT_R32G32_FLOAT:
		case DXGI_FORMAT_R8G8B8A8_UNORM:
		case DXGI_FORMAT_B8G8R8A8_UNORM:
		case DXGI_FORMAT_B8G8R8X8_UNORM:
		case DXGI_FORMAT_R10G10B10A2_UNORM:
		case DXGI_FORMAT_R16G16B16A16_UNORM:
		case DXGI_FORMAT_R16G16B16A16_FLOAT:
		case DXGI_FORMAT_R32G32B32A32_FLOAT:
		case DXGI_FORMAT_BC1_UNORM:
		case DXGI_FORMAT_BC2_UNORM:
		case DXGI_FORMAT_BC3_UNORM:
		case DXGI_FORMAT_BC4_UNORM:
		case DXGI_FORMAT_BC5_UNORM:
		case DXGI_FORMAT_BC7_UNORM:
			break;
		default:
			Logger::logError("Water initialization texture must have a normalized or floating-point format: " + path);
			return false;
		}
		next.SetName(path);
	}
	renderSystem.core.WaitForAllFrames();
	resources.descriptors.removeTextureView(initialHeightTexture);
	initialHeightTexture = std::move(next);
	if (initialHeightTexture.texture)
		resources.descriptors.createTextureView(initialHeightTexture);
	component->heightTexture = path;
	applyInitialHeight(*component, acceptedTransformation.position.y);
	return true;
}

bool WaterSystem::setHeightRange(float minimumOffset, float maximumOffset)
{
	auto* component = scene.GetComponent<ECS::WaterComponent>(entity);
	const float base = terrain.params.tileCenterOffset.y;
	const float scale = 50.0f / terrain.params.tileHeight;
	if (!component || !std::isfinite(minimumOffset) || !std::isfinite(maximumOffset) || maximumOffset < minimumOffset ||
		!std::isfinite((acceptedTransformation.position.y + minimumOffset - base) * scale) ||
		!std::isfinite((acceptedTransformation.position.y + maximumOffset - base) * scale))
	{
		Logger::logWarning("Water maximum height must be at least its minimum height");
		return false;
	}
	component->minimumHeightOffset = minimumOffset;
	component->maximumHeightOffset = maximumOffset;
	applyInitialHeight(*component, acceptedTransformation.position.y);
	return true;
}
void WaterSystem::detach()
{
	if (scene.IsAlive(entity))
		scene.DestroyEntity(entity);
}

void WaterSystem::apply(ECS::WaterComponent& component)
{
	water.enableWaterUpdating(component.updateSimulation);
	water.enableLodUpdating(component.updateLod);
}