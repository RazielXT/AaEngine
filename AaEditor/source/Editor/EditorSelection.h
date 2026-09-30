#pragma once

#include "ECS/Components.h"
#include <vector>

class ApplicationCore;

class EditorSelection
{
public:
	EditorSelection(ApplicationCore& app);

	struct Entry
	{
		ObjectTransformation origin;
		ECS::Entity entity;
		ObjectId legacyObjectId;
	};

	void select(ObjectId id, bool multi);
	void select(ECS::Entity entity, bool multi);
	void remove();
	void removeNode(ECS::Entity entity);
	void clear();
	void prune();

	bool isEcsEntity(const Entry& entry) const;
	bool isSelected(ECS::Entity entity) const;
	bool isSelected(ObjectId objectId) const;
	SceneObject getObject(const Entry& entry) const;
	RenderEntity* getRenderEntity(const Entry& entry) const;
	ObjectTransformation getTransformation(const Entry& entry) const;
	Vector3 getCenterPosition(const Entry& entry) const;
	void setTransformation(Entry& entry, const ObjectTransformation& transformation);

	bool empty() const { return items.empty(); }
	size_t size() const { return items.size(); }

	Entry& back() { return items.back(); }
	const Entry& back() const { return items.back(); }

	auto begin() { return items.begin(); }
	auto end() { return items.end(); }
	auto begin() const { return items.begin(); }
	auto end() const { return items.end(); }

	const std::vector<ObjectId>& getIds() const { return ids; }

private:
	ApplicationCore& app;

	std::vector<Entry> items;
	std::vector<ObjectId> ids;

	void refreshIds();
};
