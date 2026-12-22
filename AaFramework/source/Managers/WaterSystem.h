#pragma once

#include "ECS/Scene.h"
#include "ECS/Components.h"
#include "RenderCore/GpuTexture.h"

class EntityRenderManager;
class RenderWorld;
class RenderServices;
class WaterSim;
class RenderSystem;
struct GraphicsResources;
class ProgressiveTerrain;

class WaterSystem
{
public:
	WaterSystem(ECS::Scene& scene, EntityRenderManager& renderManager,
		RenderWorld& renderWorld, RenderServices& renderServices, WaterSim& water,
		RenderSystem& renderSystem, GraphicsResources& resources, ProgressiveTerrain& terrain);
	~WaterSystem();

	ECS::Entity create(const ObjectTransformation& transformation, bool requireResidentTerrain = true);
	void detach();
	void update(Vector3 cameraPosition);
	bool isValidPlane(const ObjectTransformation& transformation) const;
	bool setHeightTexture(const std::string& path);
	bool setHeightRange(float minimumOffset, float maximumOffset);

	ECS::Entity getEntity() const { return entity; }

private:
	void apply(ECS::WaterComponent& component);
	void applyInitialHeight(const ECS::WaterComponent& component, float level);
	bool updatePlane(const ObjectTransformation& transformation);
	bool isValidGeometry(const ObjectTransformation& transformation) const;

	ECS::Scene& scene;
	EntityRenderManager& renderManager;
	RenderWorld& renderWorld;
	RenderServices& renderServices;
	WaterSim& water;
	RenderSystem& renderSystem;
	GraphicsResources& resources;
	ProgressiveTerrain& terrain;
	GpuTexture2D terrainHeightmap;
	FileTexture initialHeightTexture;
	ObjectTransformation acceptedTransformation;
	bool awaitingTerrainCoverage{};
	ECS::Entity entity;

	uint64_t removedSubscription{};
	uint64_t changedSubscription{};
	uint64_t transformSubscription{};
};