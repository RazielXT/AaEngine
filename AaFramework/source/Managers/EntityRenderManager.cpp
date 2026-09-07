#include "EntityRenderManager.h"

EntityRenderManager::EntityRenderManager(ECS::Scene& s, RenderWorld& world)
	: scene(s), renderWorld(world)
{
	renderAddedSubscription = scene.Events<ECS::RenderComponent>().SubscribeAdded(
		[this](ECS::Entity entity, ECS::RenderComponent& component)
		{
			addRenderEntity(entity, component);
		});
	renderRemovedSubscription = scene.Events<ECS::RenderComponent>().SubscribeRemoved(
		[this](ECS::Entity entity, ECS::RenderComponent&)
		{
			scene.RemoveComponent<ECS::EntityRenderInfoComponent>(entity);
		});
	renderChangedSubscription = scene.Events<ECS::RenderComponent>().SubscribeChanged(
		[this](ECS::Entity entity, ECS::RenderComponent& component)
		{
			rebuildRenderEntity(entity, component);
		});
	runtimeRemovedSubscription = scene.Events<ECS::EntityRenderInfoComponent>().SubscribeRemoved(
		[this](ECS::Entity entity, ECS::EntityRenderInfoComponent& runtime)
		{
			removeRenderEntity(entity, runtime);
		});
	transformChangedSubscription = scene.Events<ECS::TransformComponent>().SubscribeChanged(
		[this](ECS::Entity entity, ECS::TransformComponent& component)
		{
			updateTransform(entity, component);
		});
}

EntityRenderManager::~EntityRenderManager()
{
	scene.Events<ECS::RenderComponent>().Unsubscribe(renderAddedSubscription);
	scene.Events<ECS::RenderComponent>().Unsubscribe(renderRemovedSubscription);
	scene.Events<ECS::RenderComponent>().Unsubscribe(renderChangedSubscription);
	scene.Events<ECS::EntityRenderInfoComponent>().Unsubscribe(runtimeRemovedSubscription);
	scene.Events<ECS::TransformComponent>().Unsubscribe(transformChangedSubscription);
}

ECS::Entity EntityRenderManager::create(std::string name, const ObjectTransformation& transformation,
	const ECS::RenderComponent& render, ECS::Entity parent)
{
	ECS::Entity entity = scene.CreateEntity();
	scene.AddComponent(entity, ECS::NameComponent{ std::move(name) });
	scene.AddComponent(entity, ECS::TransformComponent{ transformation });
	scene.AddComponent(entity, ECS::ParentComponent{ parent });
	scene.AddComponent(entity, render);
	return entity;
}

ECS::Entity EntityRenderManager::getEntity(ObjectId objectId) const
{
	auto it = objectEntities.find(objectId.value);
	if (it == objectEntities.end() || !scene.IsAlive(it->second))
		return {};

	return it->second;
}

ObjectId EntityRenderManager::getObjectId(ECS::Entity entity) const
{
	auto* runtime = scene.GetComponent<ECS::EntityRenderInfoComponent>(entity);
	return runtime ? runtime->objectId : ObjectId{};
}

RenderEntity* EntityRenderManager::getRenderEntity(ECS::Entity entity) const
{
	auto* runtime = scene.GetComponent<ECS::EntityRenderInfoComponent>(entity);
	return runtime ? runtime->entity : nullptr;
}

void EntityRenderManager::addRenderEntity(ECS::Entity entity, ECS::RenderComponent& component)
{
	auto* transform = scene.GetComponent<ECS::TransformComponent>(entity);
	if (!transform || !component.model)
		return;

	RenderEntity* renderEntity = renderWorld.createEntity(
		transform->transformation, *component.model, component.properties);
	renderEntity->material = component.material;

	const ObjectId objectId = renderEntity->getGlobalId();
	objectEntities[objectId.value] = entity;
	scene.AddComponent(entity, ECS::EntityRenderInfoComponent{ renderEntity, objectId });
}

void EntityRenderManager::removeRenderEntity(ECS::Entity entity, ECS::EntityRenderInfoComponent& runtime)
{
	objectEntities.erase(runtime.objectId.value);
	if (runtime.entity)
		renderWorld.removeEntity(runtime.entity);
}

void EntityRenderManager::rebuildRenderEntity(ECS::Entity entity, ECS::RenderComponent& component)
{
	scene.RemoveComponent<ECS::EntityRenderInfoComponent>(entity);
	addRenderEntity(entity, component);
}

void EntityRenderManager::updateTransform(ECS::Entity entity, ECS::TransformComponent& component)
{
	if (auto* runtime = scene.GetComponent<ECS::EntityRenderInfoComponent>(entity))
		runtime->entity->setTransformation(component.transformation, false);
}
