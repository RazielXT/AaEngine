#include "RenderFacilitySystems.h"
#include "Managers/EntityRenderManager.h"
#include "FrameCompositor/RenderContext.h"
#include "RenderObject/Terrain/ProgressiveTerrain.h"
#include "RenderObject/Vegetation/Vegetation.h"
#include "RenderObject/Grass/Grass.h"
#include "Scene/EntityInstancing.h"
#include "Utils/Logger.h"

TerrainSystem::TerrainSystem(ECS::Scene& s, EntityRenderManager& manager,
	RenderWorld& world, RenderServices& services, ProgressiveTerrain& facility)
	: scene(s), renderManager(manager), renderWorld(world), renderServices(services), terrain(facility)
{
	addedSubscription = scene.Events<ECS::TerrainComponent>().SubscribeAdded(
		[this](ECS::Entity addedEntity, ECS::TerrainComponent& component)
		{
			if (!scene.IsAlive(entity))
				activate(addedEntity, component);
		});
	removedSubscription = scene.Events<ECS::TerrainComponent>().SubscribeRemoved(
		[this](ECS::Entity removedEntity, ECS::TerrainComponent&)
		{
			if (removedEntity != entity)
				return;
			deactivate();
		});
	changedSubscription = scene.Events<ECS::TerrainComponent>().SubscribeChanged(
		[this](ECS::Entity changedEntity, ECS::TerrainComponent& component)
		{
			if (changedEntity == entity)
				apply(component);
		});
}

TerrainSystem::~TerrainSystem()
{
	scene.Events<ECS::TerrainComponent>().Unsubscribe(addedSubscription);
	scene.Events<ECS::TerrainComponent>().Unsubscribe(removedSubscription);
	scene.Events<ECS::TerrainComponent>().Unsubscribe(changedSubscription);
}

ECS::Entity TerrainSystem::attach(std::string name, ECS::Entity parent)
{
	if (scene.IsAlive(entity))
		return entity;
	auto* proxy = terrain.getRenderEntity();
	ECS::Entity owner = renderManager.create(std::move(name), proxy ? proxy->getTransformation() : ObjectTransformation{}, parent);
	scene.AddComponent(owner, ECS::TerrainComponent{});
	return owner;
}

void TerrainSystem::detach()
{
	if (scene.IsAlive(entity))
		scene.DestroyEntity(entity);
	else
		renderServices.remove(terrain);
}

void TerrainSystem::activate(ECS::Entity owner, ECS::TerrainComponent& component)
{
	entity = owner;
	apply(component);
	renderServices.provide(terrain);
	if (auto* proxy = terrain.getRenderEntity())
	{
		proxy->clearFlag(RenderObjectFlag::Disabled);
		renderManager.bindRenderObject(entity, *proxy, "Terrain Grid", ECS::RenderBindingOwnership::External, false);
	}
}

void TerrainSystem::deactivate()
{
	terrain.updateLod = false;
	if (auto* proxy = terrain.getRenderEntity())
	{
		renderManager.unbindRenderObject(proxy->getGlobalId());
		proxy->setFlag(RenderObjectFlag::Disabled);
	}
	renderServices.remove(terrain);
	entity = {};
}

void TerrainSystem::apply(ECS::TerrainComponent& component)
{
	terrain.updateLod = component.updateLod;
}

VegetationSystem::VegetationSystem(ECS::Scene& s, EntityRenderManager& manager,
	RenderWorld& world, RenderServices& services, Vegetation& facility)
	: scene(s), renderManager(manager), renderWorld(world), renderServices(services), vegetation(facility)
{
	addedSubscription = scene.Events<ECS::VegetationComponent>().SubscribeAdded(
		[this](ECS::Entity addedEntity, ECS::VegetationComponent& component)
		{
			if (!scene.IsAlive(entity))
				activate(addedEntity, component);
		});
	removedSubscription = scene.Events<ECS::VegetationComponent>().SubscribeRemoved(
		[this](ECS::Entity removedEntity, ECS::VegetationComponent&)
		{
			if (removedEntity != entity)
				return;
			deactivate();
		});
	changedSubscription = scene.Events<ECS::VegetationComponent>().SubscribeChanged(
		[this](ECS::Entity changedEntity, ECS::VegetationComponent& component)
		{
			if (changedEntity == entity)
				apply(component);
		});
}

VegetationSystem::~VegetationSystem()
{
	scene.Events<ECS::VegetationComponent>().Unsubscribe(addedSubscription);
	scene.Events<ECS::VegetationComponent>().Unsubscribe(removedSubscription);
	scene.Events<ECS::VegetationComponent>().Unsubscribe(changedSubscription);
}

ECS::Entity VegetationSystem::attach(std::string name, ECS::Entity parent)
{
	if (scene.IsAlive(entity))
		return entity;
	auto* proxy = vegetation.getRenderEntity();
	ECS::Entity owner = renderManager.create(std::move(name), proxy ? proxy->getTransformation() : ObjectTransformation{}, parent);
	scene.AddComponent(owner, ECS::VegetationComponent{});
	return owner;
}

void VegetationSystem::detach()
{
	if (scene.IsAlive(entity))
		scene.DestroyEntity(entity);
	else
		renderServices.remove(vegetation);
}

void VegetationSystem::activate(ECS::Entity owner, ECS::VegetationComponent& component)
{
	entity = owner;
	apply(component);
	renderServices.provide(vegetation);
	for (auto* proxy : vegetation.getRenderEntities())
	{
		proxy->clearFlag(RenderObjectFlag::Disabled);
		renderManager.bindRenderObject(entity, *proxy, "Vegetation Grid", ECS::RenderBindingOwnership::External, false);
	}
}

void VegetationSystem::deactivate()
{
	vegetation.enableUpdating(false);
	for (auto* proxy : vegetation.getRenderEntities())
	{
		renderManager.unbindRenderObject(proxy->getGlobalId());
		proxy->setFlag(RenderObjectFlag::Disabled);
	}
	renderServices.remove(vegetation);
	entity = {};
}

void VegetationSystem::apply(ECS::VegetationComponent& component)
{
	vegetation.enableUpdating(component.updating);
}

GrassSystem::GrassSystem(ECS::Scene& s, EntityRenderManager& manager,
	RenderWorld& world, RenderServices& services, Grass& facility)
	: scene(s), renderManager(manager), renderWorld(world), renderServices(services), grass(facility)
{
	addedSubscription = scene.Events<ECS::GrassComponent>().SubscribeAdded(
		[this](ECS::Entity addedEntity, ECS::GrassComponent& component)
		{
			if (!scene.IsAlive(entity))
				activate(addedEntity, component);
		});
	removedSubscription = scene.Events<ECS::GrassComponent>().SubscribeRemoved(
		[this](ECS::Entity removedEntity, ECS::GrassComponent&)
		{
			if (removedEntity != entity)
				return;
			deactivate();
		});
	changedSubscription = scene.Events<ECS::GrassComponent>().SubscribeChanged(
		[this](ECS::Entity changedEntity, ECS::GrassComponent& component)
		{
			if (changedEntity == entity)
				apply(component);
		});
}

GrassSystem::~GrassSystem()
{
	scene.Events<ECS::GrassComponent>().Unsubscribe(addedSubscription);
	scene.Events<ECS::GrassComponent>().Unsubscribe(removedSubscription);
	scene.Events<ECS::GrassComponent>().Unsubscribe(changedSubscription);
}

ECS::Entity GrassSystem::attach(std::string name, ECS::Entity parent)
{
	if (scene.IsAlive(entity))
		return entity;
	auto* proxy = grass.getRenderEntity();
	ECS::Entity owner = renderManager.create(std::move(name), proxy ? proxy->getTransformation() : ObjectTransformation{}, parent);
	scene.AddComponent(owner, ECS::GrassComponent{});
	return owner;
}

void GrassSystem::detach()
{
	if (scene.IsAlive(entity))
		scene.DestroyEntity(entity);
	else
		renderServices.remove(grass);
}

void GrassSystem::activate(ECS::Entity owner, ECS::GrassComponent& component)
{
	entity = owner;
	apply(component);
	renderServices.provide(grass);
	if (auto* proxy = grass.getRenderEntity())
	{
		proxy->clearFlag(RenderObjectFlag::Disabled);
		renderManager.bindRenderObject(entity, *proxy, "Grass Grid", ECS::RenderBindingOwnership::External, false);
	}
}

void GrassSystem::deactivate()
{
	grass.enableUpdating(false);
	if (auto* proxy = grass.getRenderEntity())
	{
		renderManager.unbindRenderObject(proxy->getGlobalId());
		proxy->setFlag(RenderObjectFlag::Disabled);
	}
	renderServices.remove(grass);
	entity = {};
}

void GrassSystem::apply(ECS::GrassComponent& component)
{
	grass.enableUpdating(component.updating);
}

InstancingSystem::InstancingSystem(ECS::Scene& s, EntityRenderManager& manager,
	RenderWorld& world, RenderServices& services, InstancingManager& facility)
	: scene(s), renderManager(manager), renderWorld(world), renderServices(services), instancing(facility)
{
	addedSubscription = scene.Events<ECS::InstancingComponent>().SubscribeAdded(
		[this](ECS::Entity addedEntity, ECS::InstancingComponent& component)
		{
			if (!scene.IsAlive(entity))
				activate(addedEntity, component);
		});
	removedSubscription = scene.Events<ECS::InstancingComponent>().SubscribeRemoved(
		[this](ECS::Entity removedEntity, ECS::InstancingComponent&)
		{
			if (removedEntity != entity)
				return;
			deactivate();
		});
	changedSubscription = scene.Events<ECS::InstancingComponent>().SubscribeChanged(
		[this](ECS::Entity changedEntity, ECS::InstancingComponent& component)
		{
			if (changedEntity == entity)
				apply(component);
		});
	transformChangedSubscription = scene.Events<ECS::TransformComponent>().SubscribeChanged(
		[this](ECS::Entity changedEntity, ECS::TransformComponent& transform)
		{
			if (auto* instance = scene.GetComponent<ECS::InstanceComponent>(changedEntity))
				instancing.setTransformation(instance->objectId, transform.transformation);
		});
}

InstancingSystem::~InstancingSystem()
{
	scene.Events<ECS::TransformComponent>().Unsubscribe(transformChangedSubscription);
	scene.Events<ECS::InstancingComponent>().Unsubscribe(addedSubscription);
	scene.Events<ECS::InstancingComponent>().Unsubscribe(removedSubscription);
	scene.Events<ECS::InstancingComponent>().Unsubscribe(changedSubscription);
}

ECS::Entity InstancingSystem::attach(std::string name, ECS::Entity parent)
{
	if (scene.IsAlive(entity))
		return entity;
	ECS::Entity owner = renderManager.create(std::move(name), {}, parent);
	scene.AddComponent(owner, ECS::InstancingComponent{});
	return owner;
}

void InstancingSystem::detach()
{
	if (scene.IsAlive(entity))
		scene.DestroyEntity(entity);
	else
		renderServices.remove(instancing);
}

void InstancingSystem::activate(ECS::Entity owner, ECS::InstancingComponent& component)
{
	entity = owner;
	apply(component);
	renderServices.provide(instancing);
	for (const auto& [groupId, group] : instancing.getGroups())
	{
		createGroup("Group " + std::to_string(groupId), groupId);
	}
}

ECS::Entity InstancingSystem::build(std::string name, const InstanceGroupDescription& description)
{
	if (!scene.IsAlive(entity))
	{
		Logger::logWarning("Attach InstancingSystem before creating instance groups");
		return {};
	}
	auto* group = instancing.build(renderWorld, description);
	if (!group)
		return {};
	return createGroup(std::move(name), group->entity->getGlobalId().getGroupId());
}

ECS::Entity InstancingSystem::buildHeightmap(std::string name, const HeightmapInstanceGroupDescription& description, const ProgressiveTerrain& terrain)
{
	if (!scene.IsAlive(entity))
	{
		Logger::logWarning("Attach InstancingSystem before creating instance groups");
		return {};
	}
	auto* group = instancing.buildHeightmap(renderWorld, description, terrain);
	if (!group)
		return {};
	return createGroup(std::move(name), group->entity->getGlobalId().getGroupId());
}

ECS::Entity InstancingSystem::createGroup(std::string name, UINT groupId)
{
	auto* group = instancing.getGroup(groupId);
	for (ECS::Entity existing : scene.Entities())
	{
		auto* component = scene.GetComponent<ECS::InstanceGroupComponent>(existing);
		if (component && component->groupId == groupId)
		{
			scene.AddComponent(existing, ECS::ParentComponent{ entity });
			for (auto& sector : group->sectors)
			{
				sector.entity->clearFlag(RenderObjectFlag::Disabled);
				renderManager.bindRenderObject(existing, *sector.entity, "Instance Sector",
					ECS::RenderBindingOwnership::External, false);
			}
			return existing;
		}
	}

	auto owner = renderManager.create(std::move(name), {}, entity);
	scene.AddComponent(owner, ECS::InstanceGroupComponent{ groupId, group->heightmapPlaced });
	for (UINT index = 0; index < group->sectors.size(); index++)
	{
		auto* proxy = group->sectors[index].entity;
		proxy->clearFlag(RenderObjectFlag::Disabled);
		renderManager.bindRenderObject(owner, *proxy, "Instance Sector " + std::to_string(index),
			ECS::RenderBindingOwnership::External, false);
	}
	for (UINT index = 0; index < group->entities.size(); index++)
	{
		ObjectId id(index, ObjectType::Instanced, groupId);
		auto instance = renderManager.create("Instance " + std::to_string(index), group->entities[index].transformation, owner);
		scene.AddComponent(instance, ECS::InstanceComponent{ id });
		renderManager.bindRenderObject(instance, *group->getEntity(index), id, "Instance");
	}
	return owner;
}

void InstancingSystem::deactivate()
{
	instancing.enableUpdating(false);
	for (auto* proxy : instancing.getRenderEntities())
	{
		renderManager.unbindRenderObject(proxy->getGlobalId());
		proxy->setFlag(RenderObjectFlag::Disabled);
	}
	renderServices.remove(instancing);
	entity = {};
}

void InstancingSystem::apply(ECS::InstancingComponent& component)
{
	instancing.enableUpdating(component.updating);
}