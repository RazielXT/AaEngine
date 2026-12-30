#pragma once

#include "../ECS/Scene.h"
#include "../ECS/Components.h"

#include <unordered_map>

class EntityRenderManager
{
public:

	EntityRenderManager(ECS::Scene& scene, RenderWorld& renderWorld);
	~EntityRenderManager();

	ECS::Entity create(std::string name, const ObjectTransformation& transformation,
		ECS::Entity parent = {});
	ECS::Entity create(std::string name, const ObjectTransformation& transformation,
		const ECS::RenderComponent& render, ECS::Entity parent = {});

	void bindRenderObject(ECS::Entity owner, RenderEntity& renderEntity, std::string role,
		ECS::RenderBindingOwnership ownership = ECS::RenderBindingOwnership::External,
		bool syncTransform = true);
	void unbindRenderObject(ObjectId objectId);
	void bindRenderObject(ECS::Entity owner, RenderEntity& renderEntity, ObjectId objectId, std::string role);

	ECS::Entity getEntity(ObjectId objectId) const;
	ObjectId getObjectId(ECS::Entity entity) const;
	RenderEntity* getRenderEntity(ECS::Entity entity) const;
	RenderWorld& getRenderWorld() { return renderWorld; }
	const std::vector<ECS::RenderBinding>* getRenderBindings(ECS::Entity entity) const;
	void initializeTransformation(ECS::Entity entity, const ObjectTransformation& transformation);

private:
	void bindRenderObject(ECS::Entity owner, RenderEntity& renderEntity, ObjectId objectId,
		std::string role, ECS::RenderBindingOwnership ownership, bool syncTransform);
	void addRenderEntity(ECS::Entity entity, ECS::RenderComponent& component);
	void removeRenderEntities(ECS::Entity entity, ECS::EntityRenderInfoComponent& runtime);
	void rebuildRenderEntity(ECS::Entity entity, ECS::RenderComponent& component);
	void updateTransform(ECS::Entity entity, ECS::TransformComponent& component);

	ECS::Scene& scene;
	RenderWorld& renderWorld;
	std::unordered_map<uint32_t, ECS::Entity> objectEntities;

	uint64_t renderAddedSubscription{};
	uint64_t renderRemovedSubscription{};
	uint64_t renderChangedSubscription{};
	uint64_t runtimeRemovedSubscription{};
	uint64_t transformChangedSubscription{};
};