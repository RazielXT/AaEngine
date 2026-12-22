#include "EditorSelection.h"
#include "Editor/EntityPicker.h"
#include "ApplicationCore.h"
#include "Utils/Logger.h"

EditorSelection::EditorSelection(ApplicationCore& a) : app(a)
{
}

void EditorSelection::select(ObjectId selectedId, bool multi)
{
	ECS::Entity entity = app.entityRenderManager.getEntity(selectedId);
	if (app.scene.IsAlive(entity))
	{
		select(entity, multi);
		return;
	}

	prune();
	bool add = true;
	if (!multi)
	{
		items.clear();
	}
	else
	{
		for (auto it = items.begin(); it != items.end(); ++it)
		{
			if (!app.scene.IsAlive(it->entity) && it->legacyObjectId == selectedId)
			{
				items.erase(it);
				add = false;
				break;
			}
		}
	}

	if (add)
		if (auto object = app.renderWorld.getObject(selectedId))
			items.push_back({ object.getTransformation(), {}, selectedId });

	refreshIds();
}

void EditorSelection::select(ECS::Entity selectedEntity, bool multi)
{
	prune();

	bool add = true;

	if (!multi)
	{
		items.clear();
	}
	else
	{
		for (auto it = items.begin(); it != items.end(); it++)
		{
			if (it->entity == selectedEntity)
			{
				items.erase(it);
				add = false;
				break;
			}
		}
	}

	if (add && app.scene.IsAlive(selectedEntity))
	{
		if (auto* transform = app.scene.GetComponent<ECS::TransformComponent>(selectedEntity))
			items.push_back({ transform->transformation, selectedEntity, {} });
	}

	refreshIds();
}

void EditorSelection::remove()
{
	const auto selected = items;
	for (const auto& entry : selected)
	{
		if (isEcsEntity(entry))
		{
			if (app.scene.HasComponent<ECS::InstanceComponent>(entry.entity)
				|| app.scene.HasComponent<ECS::InstanceGroupComponent>(entry.entity))
				Logger::logWarning("Deleting individual instances or instance groups is not supported");
			else
				removeNode(entry.entity);
		}
		else if (entry.legacyObjectId.getObjectType() == ObjectType::Instanced)
			Logger::logWarning("Deleting individual instances is not supported");
		else
			app.renderWorld.removeEntity(entry.legacyObjectId);
	}

	clear();
}

void EditorSelection::removeNode(ECS::Entity entity)
{
	std::vector<ECS::Entity> children;
	for (ECS::Entity candidate : app.scene.Entities())
	{
		auto* parent = app.scene.GetComponent<ECS::ParentComponent>(candidate);
		if (parent && parent->parent == entity)
			children.push_back(candidate);
	}

	for (ECS::Entity child : children)
		removeNode(child);

	app.scene.DestroyEntity(entity);
}

void EditorSelection::clear()
{
	items.clear();
	refreshIds();
}

void EditorSelection::prune()
{
	std::erase_if(items, [this](const Entry& entry)
	{
		return app.scene.IsAlive(entry.entity)
			? false
			: !app.renderWorld.getObject(entry.legacyObjectId);
	});
	refreshIds();
}

bool EditorSelection::isEcsEntity(const Entry& entry) const
{
	return app.scene.IsAlive(entry.entity);
}

bool EditorSelection::isSelected(ECS::Entity entity) const
{
	for (const Entry& entry : items)
		if (entry.entity == entity)
			return true;

	return false;
}

bool EditorSelection::isSelected(ObjectId objectId) const
{
	for (ObjectId selectedId : ids)
		if (selectedId == objectId)
			return true;

	return false;
}

SceneObject EditorSelection::getObject(const Entry& entry) const
{
	ObjectId objectId = isEcsEntity(entry)
		? app.entityRenderManager.getObjectId(entry.entity)
		: entry.legacyObjectId;
	return app.renderWorld.getObject(objectId);
}

RenderEntity* EditorSelection::getRenderEntity(const Entry& entry) const
{
	if (isEcsEntity(entry))
		return app.entityRenderManager.getRenderEntity(entry.entity);

	return getObject(entry).entity;
}

ObjectTransformation EditorSelection::getTransformation(const Entry& entry) const
{
	if (isEcsEntity(entry))
	{
		auto* transform = app.scene.GetComponent<ECS::TransformComponent>(entry.entity);
		return transform ? transform->transformation : ObjectTransformation{};
	}

	auto object = getObject(entry);
	return object ? object.getTransformation() : ObjectTransformation{};
}

Vector3 EditorSelection::getCenterPosition(const Entry& entry) const
{
	if (isEcsEntity(entry) && app.scene.HasComponent<ECS::WaterComponent>(entry.entity))
		return getTransformation(entry).position;
	if (auto object = getObject(entry))
		return object.getCenterPosition();

	return getTransformation(entry).position;
}

void EditorSelection::setTransformation(Entry& entry, const ObjectTransformation& transformation)
{
	if (!isEcsEntity(entry))
	{
		if (auto object = getObject(entry))
			object.setTransformation(transformation);
		return;
	}

	auto* component = app.scene.GetComponent<ECS::TransformComponent>(entry.entity);
	if (!component)
		return;

	component->transformation = transformation;
	app.scene.NotifyComponentChanged<ECS::TransformComponent>(entry.entity);
}

void EditorSelection::refreshIds()
{
	ids.clear();
	for (const auto& entry : items)
	{
		ObjectId id = isEcsEntity(entry)
			? app.entityRenderManager.getObjectId(entry.entity)
			: entry.legacyObjectId;
		if (id)
			ids.push_back(id);
	}

	EntityPicker::Get().active = ids;
}
