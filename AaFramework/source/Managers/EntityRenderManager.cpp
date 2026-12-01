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
			removeRenderEntities(entity, runtime);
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
	ECS::Entity parent)
{
	ECS::Entity entity = scene.CreateEntity();
	scene.AddComponent(entity, ECS::NameComponent{ std::move(name) });
	scene.AddComponent(entity, ECS::TransformComponent{ transformation });
	scene.AddComponent(entity, ECS::ParentComponent{ parent });
	return entity;
}

ECS::Entity EntityRenderManager::create(std::string name, const ObjectTransformation& transformation,
	const ECS::RenderComponent& render, ECS::Entity parent)
{
	ECS::Entity entity = create(std::move(name), transformation, parent);
	scene.AddComponent(entity, render);
	return entity;
}

void EntityRenderManager::bindRenderObject(ECS::Entity owner, RenderEntity& renderEntity, std::string role,
	ECS::RenderBindingOwnership ownership, bool syncTransform)
{
	bindRenderObject(owner, renderEntity, renderEntity.getGlobalId(), std::move(role), ownership, syncTransform);
}

void EntityRenderManager::bindRenderObject(ECS::Entity owner, RenderEntity& renderEntity, ObjectId objectId, std::string role)
{
	bindRenderObject(owner, renderEntity, objectId, std::move(role), ECS::RenderBindingOwnership::External, false);
}

void EntityRenderManager::bindRenderObject(ECS::Entity owner, RenderEntity& renderEntity, ObjectId objectId,
	std::string role, ECS::RenderBindingOwnership ownership, bool syncTransform)
{
	if (!scene.IsAlive(owner))
		return;

	if (auto existingOwner = getEntity(objectId); scene.IsAlive(existingOwner))
		unbindRenderObject(objectId);

	auto* runtime = scene.GetComponent<ECS::EntityRenderInfoComponent>(owner);
	if (!runtime)
	{
		ECS::EntityRenderInfoComponent newRuntime;
		newRuntime.bindings.push_back({ &renderEntity, objectId, std::move(role), ownership, syncTransform });
		scene.AddComponent(owner, std::move(newRuntime));
	}
	else
	{
		runtime->bindings.push_back({ &renderEntity, objectId, std::move(role), ownership, syncTransform });
		scene.NotifyComponentChanged<ECS::EntityRenderInfoComponent>(owner);
	}

	objectEntities[objectId.value] = owner;
}

void EntityRenderManager::unbindRenderObject(ObjectId objectId)
{
	auto ownerIt = objectEntities.find(objectId.value);
	if (ownerIt == objectEntities.end())
		return;

	const ECS::Entity owner = ownerIt->second;
	objectEntities.erase(ownerIt);

	auto* runtime = scene.GetComponent<ECS::EntityRenderInfoComponent>(owner);
	if (!runtime)
		return;

	std::erase_if(runtime->bindings, [objectId](const ECS::RenderBinding& binding)
	{
		return binding.objectId == objectId;
	});

	if (runtime->bindings.empty())
		scene.RemoveComponent<ECS::EntityRenderInfoComponent>(owner);
	else
		scene.NotifyComponentChanged<ECS::EntityRenderInfoComponent>(owner);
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
	return runtime && !runtime->bindings.empty() ? runtime->bindings.front().objectId : ObjectId{};
}

RenderEntity* EntityRenderManager::getRenderEntity(ECS::Entity entity) const
{
	auto* runtime = scene.GetComponent<ECS::EntityRenderInfoComponent>(entity);
	return runtime && !runtime->bindings.empty() ? runtime->bindings.front().entity : nullptr;
}

const std::vector<ECS::RenderBinding>* EntityRenderManager::getRenderBindings(ECS::Entity entity) const
{
	auto* runtime = scene.GetComponent<ECS::EntityRenderInfoComponent>(entity);
	return runtime ? &runtime->bindings : nullptr;
}

void EntityRenderManager::initializeTransformation(ECS::Entity entity,
	const ObjectTransformation& transformation)
{
	auto* transform = scene.GetComponent<ECS::TransformComponent>(entity);
	if (!transform)
		return;

	transform->transformation = transformation;
	scene.NotifyComponentChanged<ECS::TransformComponent>(entity);

	if (auto* runtime = scene.GetComponent<ECS::EntityRenderInfoComponent>(entity))
		for (const ECS::RenderBinding& binding : runtime->bindings)
			if (binding.entity && binding.syncTransform)
				binding.entity->setTransformation(transformation, true);
}

void EntityRenderManager::addRenderEntity(ECS::Entity entity, ECS::RenderComponent& component)
{
	auto* transform = scene.GetComponent<ECS::TransformComponent>(entity);
	if (!transform || !component.model)
		return;

	RenderEntity* renderEntity = renderWorld.createEntity(
		transform->transformation, *component.model, component.properties);
	renderEntity->material = component.material;

	bindRenderObject(entity, *renderEntity, "Render", ECS::RenderBindingOwnership::Component);
}

void EntityRenderManager::removeRenderEntities(ECS::Entity entity, ECS::EntityRenderInfoComponent& runtime)
{
	for (const ECS::RenderBinding& binding : runtime.bindings)
	{
		objectEntities.erase(binding.objectId.value);
		if (binding.entity && binding.ownership == ECS::RenderBindingOwnership::Component)
			renderWorld.removeEntity(binding.entity);
	}
}

void EntityRenderManager::rebuildRenderEntity(ECS::Entity entity, ECS::RenderComponent& component)
{
	scene.RemoveComponent<ECS::EntityRenderInfoComponent>(entity);
	addRenderEntity(entity, component);
}

void EntityRenderManager::updateTransform(ECS::Entity entity, ECS::TransformComponent& component)
{
	if (auto* runtime = scene.GetComponent<ECS::EntityRenderInfoComponent>(entity))
		for (ECS::RenderBinding& binding : runtime->bindings)
			if (binding.entity && binding.syncTransform)
				binding.entity->setTransformation(component.transformation, false);
}
