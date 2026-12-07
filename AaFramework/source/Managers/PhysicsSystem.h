#pragma once

#include "../ECS/Scene.h"
#include "../ECS/Components.h"
#include "../Physics/PhysicsUpdater.h"
#include "../Physics/JoltHeader.h"

#include <Jolt/Physics/Body/BodyID.h>
#include <Jolt/Physics/Collision/CollisionGroup.h>
#include <Jolt/Physics/Constraints/TwoBodyConstraint.h>
#include <unordered_map>
#include <vector>

class PhysicsManager;

class PhysicsSystem : public PhysicsUpdater
{
public:
	PhysicsSystem(ECS::Scene& scene, PhysicsManager& physics);
	~PhysicsSystem();

	void updatePhysics(float dt) override;
	void afterPhysics(float dt) override;
	bool addHingeConstraint(ECS::Entity body1, ECS::Entity body2, Vector3 worldAnchor, Vector3 worldAxis,
		Vector3 worldNormal, float maxFrictionTorque);
	bool setAngularVelocity(ECS::Entity entity, Vector3 velocity);
	bool setCollisionGroup(ECS::Entity entity, const JPH::CollisionGroup& group);

private:
	void tryCreateBody(ECS::Entity entity);
	void removeBody(ECS::Entity entity);
	void removeConstraintsFor(ECS::Entity entity);
	void rebuildBody(ECS::Entity entity);
	void updateBodyTransform(ECS::Entity entity, ECS::TransformComponent& transform);

	struct ActiveConstraint
	{
		ECS::Entity body1;
		ECS::Entity body2;
		JPH::Ref<JPH::TwoBodyConstraint> constraint;
	};

	ECS::Scene& scene;
	PhysicsManager& physics;
	std::unordered_map<ECS::Entity, JPH::BodyID, ECS::EntityHash> bodies;
	std::vector<ActiveConstraint> constraints;
	bool publishingTransforms{};

	uint64_t rigidBodyAddedSubscription{};
	uint64_t rigidBodyRemovedSubscription{};
	uint64_t rigidBodyChangedSubscription{};
	uint64_t colliderAddedSubscription{};
	uint64_t colliderRemovedSubscription{};
	uint64_t colliderChangedSubscription{};
	uint64_t transformChangedSubscription{};
};
