#pragma once

#include "../ECS/Scene.h"
#include "../ECS/Components.h"
#include "../Physics/PhysicsUpdater.h"
#include "../Physics/JoltHeader.h"

#include <Jolt/Physics/Body/BodyID.h>
#include <unordered_map>

class PhysicsManager;

class PhysicsSystem : public PhysicsUpdater
{
public:
	PhysicsSystem(ECS::Scene& scene, PhysicsManager& physics);
	~PhysicsSystem();

	void updatePhysics(float dt) override;
	void afterPhysics(float dt) override;

private:
	void tryCreateBody(ECS::Entity entity);
	void removeBody(ECS::Entity entity);
	void rebuildBody(ECS::Entity entity);
	void updateBodyTransform(ECS::Entity entity, ECS::TransformComponent& transform);

	ECS::Scene& scene;
	PhysicsManager& physics;
	std::unordered_map<ECS::Entity, JPH::BodyID, ECS::EntityHash> bodies;
	bool publishingTransforms{};

	uint64_t rigidBodyAddedSubscription{};
	uint64_t rigidBodyRemovedSubscription{};
	uint64_t rigidBodyChangedSubscription{};
	uint64_t colliderAddedSubscription{};
	uint64_t colliderRemovedSubscription{};
	uint64_t colliderChangedSubscription{};
	uint64_t transformChangedSubscription{};
};
