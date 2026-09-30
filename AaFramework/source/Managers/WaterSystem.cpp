#include "WaterSystem.h"
#include "Managers/EntityRenderManager.h"
#include "FrameCompositor/RenderContext.h"
#include "RenderObject/WaterSim/WaterSim.h"

WaterSystem::WaterSystem(ECS::Scene& s, EntityRenderManager& manager,
	RenderWorld& world, RenderServices& services, WaterSim& waterSim)
	: scene(s), renderManager(manager), renderWorld(world), renderServices(services), water(waterSim)
{
	removedSubscription = scene.Events<ECS::WaterComponent>().SubscribeRemoved(
		[this](ECS::Entity removedEntity, ECS::WaterComponent&)
		{
			if (removedEntity != entity)
				return;

			if (auto* renderEntity = water.getRenderEntity())
				renderManager.unbindRenderObject(renderEntity->getGlobalId());
			water.detach(renderWorld);

			renderServices.remove(water);
			entity = {};
		});
	changedSubscription = scene.Events<ECS::WaterComponent>().SubscribeChanged(
		[this](ECS::Entity changedEntity, ECS::WaterComponent& component)
		{
			if (changedEntity == entity)
				apply(component);
		});
}

WaterSystem::~WaterSystem()
{
	scene.Events<ECS::WaterComponent>().Unsubscribe(removedSubscription);
	scene.Events<ECS::WaterComponent>().Unsubscribe(changedSubscription);
}

ECS::Entity WaterSystem::attach(std::string name, ECS::Entity parent)
{
	if (scene.IsAlive(entity))
		return entity;

	auto* renderEntity = water.getRenderEntity();
	const ObjectTransformation transformation = renderEntity
		? renderEntity->getTransformation()
		: ObjectTransformation{};
	entity = renderManager.create(std::move(name), transformation, parent);
	auto& component = scene.AddComponent(entity, ECS::WaterComponent{});
	apply(component);
	renderServices.provide(water);

	if (renderEntity)
		renderManager.bindRenderObject(entity, *renderEntity, "Water Surface");

	return entity;
}

void WaterSystem::detach()
{
	if (scene.IsAlive(entity))
		scene.DestroyEntity(entity);
	else
		renderServices.remove(water);
}

void WaterSystem::apply(ECS::WaterComponent& component)
{
	water.enableWaterUpdating(component.updateSimulation);
	water.enableLodUpdating(component.updateLod);
}