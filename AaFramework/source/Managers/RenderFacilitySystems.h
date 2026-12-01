#pragma once

#include "ECS/Scene.h"
#include "ECS/Components.h"

class EntityRenderManager;
class RenderWorld;
class RenderServices;
class ProgressiveTerrain;
class Vegetation;
class Grass;
class InstancingManager;
struct InstanceGroupDescription;
struct HeightmapInstanceGroupDescription;

class TerrainSystem
{
public:
	TerrainSystem(ECS::Scene& scene, EntityRenderManager& renderManager,
		RenderWorld& renderWorld, RenderServices& renderServices, ProgressiveTerrain& terrain);
	~TerrainSystem();

	ECS::Entity attach(std::string name = "Terrain", ECS::Entity parent = {});
	void detach();

private:
	void activate(ECS::Entity entity, ECS::TerrainComponent& component);
	void deactivate();
	void apply(ECS::TerrainComponent& component);

	ECS::Scene& scene;
	EntityRenderManager& renderManager;
	RenderWorld& renderWorld;
	RenderServices& renderServices;
	ProgressiveTerrain& terrain;
	ECS::Entity entity;
	uint64_t addedSubscription{};
	uint64_t removedSubscription{};
	uint64_t changedSubscription{};
};

class VegetationSystem
{
public:
	VegetationSystem(ECS::Scene& scene, EntityRenderManager& renderManager,
		RenderWorld& renderWorld, RenderServices& renderServices, Vegetation& vegetation);
	~VegetationSystem();

	ECS::Entity attach(std::string name = "Vegetation", ECS::Entity parent = {});
	void detach();

private:
	void activate(ECS::Entity entity, ECS::VegetationComponent& component);
	void deactivate();
	void apply(ECS::VegetationComponent& component);

	ECS::Scene& scene;
	EntityRenderManager& renderManager;
	RenderWorld& renderWorld;
	RenderServices& renderServices;
	Vegetation& vegetation;
	ECS::Entity entity;
	uint64_t addedSubscription{};
	uint64_t removedSubscription{};
	uint64_t changedSubscription{};
};

class GrassSystem
{
public:
	GrassSystem(ECS::Scene& scene, EntityRenderManager& renderManager,
		RenderWorld& renderWorld, RenderServices& renderServices, Grass& grass);
	~GrassSystem();

	ECS::Entity attach(std::string name = "Grass", ECS::Entity parent = {});
	void detach();

private:
	void activate(ECS::Entity entity, ECS::GrassComponent& component);
	void deactivate();
	void apply(ECS::GrassComponent& component);

	ECS::Scene& scene;
	EntityRenderManager& renderManager;
	RenderWorld& renderWorld;
	RenderServices& renderServices;
	Grass& grass;
	ECS::Entity entity;
	uint64_t addedSubscription{};
	uint64_t removedSubscription{};
	uint64_t changedSubscription{};
};

class InstancingSystem
{
public:
	InstancingSystem(ECS::Scene& scene, EntityRenderManager& renderManager,
		RenderWorld& renderWorld, RenderServices& renderServices, InstancingManager& instancing);
	~InstancingSystem();

	ECS::Entity attach(std::string name = "Instancing", ECS::Entity parent = {});
	void detach();
	ECS::Entity build(std::string name, const InstanceGroupDescription& description);
	ECS::Entity buildHeightmap(std::string name, const HeightmapInstanceGroupDescription& description, const ProgressiveTerrain& terrain);

private:
	ECS::Entity createGroup(std::string name, UINT groupId);
	void activate(ECS::Entity entity, ECS::InstancingComponent& component);
	void deactivate();
	void apply(ECS::InstancingComponent& component);

	ECS::Scene& scene;
	EntityRenderManager& renderManager;
	RenderWorld& renderWorld;
	RenderServices& renderServices;
	InstancingManager& instancing;
	uint64_t transformChangedSubscription{};
	ECS::Entity entity;
	uint64_t addedSubscription{};
	uint64_t removedSubscription{};
	uint64_t changedSubscription{};
};