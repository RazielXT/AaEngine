#pragma once

#include "ECS/Scene.h"
#include "ECS/Components.h"

class EntityRenderManager;
class RenderWorld;
class RenderServices;
class WaterSim;

class WaterSystem
{
public:
	WaterSystem(ECS::Scene& scene, EntityRenderManager& renderManager,
		RenderWorld& renderWorld, RenderServices& renderServices, WaterSim& water);
	~WaterSystem();

	ECS::Entity attach(std::string name = "Water", ECS::Entity parent = {});
	void detach();

	ECS::Entity getEntity() const { return entity; }

private:
	void apply(ECS::WaterComponent& component);

	ECS::Scene& scene;
	EntityRenderManager& renderManager;
	RenderWorld& renderWorld;
	RenderServices& renderServices;
	WaterSim& water;
	ECS::Entity entity;

	uint64_t removedSubscription{};
	uint64_t changedSubscription{};
};