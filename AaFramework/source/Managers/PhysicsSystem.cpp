#include "PhysicsSystem.h"
#include "../Physics/PhysicsManager.h"
#include "Resources/Model/VertexBufferModel.h"
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Body/BodyLockMulti.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>

namespace
{
	JPH::RVec3 toPosition(const Vector3& position)
	{
		return { position.x, position.y, position.z };
	}

	JPH::Quat toRotation(const Quaternion& rotation)
	{
		return { rotation.x, rotation.y, rotation.z, rotation.w };
	}
}

PhysicsSystem::PhysicsSystem(ECS::Scene& s, PhysicsManager& manager)
	: scene(s), physics(manager)
{
	rigidBodyAddedSubscription = scene.Events<ECS::RigidBodyComponent>().SubscribeAdded(
		[this](ECS::Entity entity, ECS::RigidBodyComponent&) { tryCreateBody(entity); });
	rigidBodyRemovedSubscription = scene.Events<ECS::RigidBodyComponent>().SubscribeRemoved(
		[this](ECS::Entity entity, ECS::RigidBodyComponent&) { removeBody(entity); });
	rigidBodyChangedSubscription = scene.Events<ECS::RigidBodyComponent>().SubscribeChanged(
		[this](ECS::Entity entity, ECS::RigidBodyComponent&) { rebuildBody(entity); });
	colliderAddedSubscription = scene.Events<ECS::ColliderComponent>().SubscribeAdded(
		[this](ECS::Entity entity, ECS::ColliderComponent&) { tryCreateBody(entity); });
	colliderRemovedSubscription = scene.Events<ECS::ColliderComponent>().SubscribeRemoved(
		[this](ECS::Entity entity, ECS::ColliderComponent&) { removeBody(entity); });
	colliderChangedSubscription = scene.Events<ECS::ColliderComponent>().SubscribeChanged(
		[this](ECS::Entity entity, ECS::ColliderComponent&) { rebuildBody(entity); });
	transformChangedSubscription = scene.Events<ECS::TransformComponent>().SubscribeChanged(
		[this](ECS::Entity entity, ECS::TransformComponent& transform) { updateBodyTransform(entity, transform); });

	physics.updaters.insert(this);
}

PhysicsSystem::~PhysicsSystem()
{
	for (const ActiveConstraint& active : constraints)
		if (physics.system)
			physics.system->RemoveConstraint(active.constraint);
	constraints.clear();

	physics.updaters.erase(this);
	scene.Events<ECS::RigidBodyComponent>().Unsubscribe(rigidBodyAddedSubscription);
	scene.Events<ECS::RigidBodyComponent>().Unsubscribe(rigidBodyRemovedSubscription);
	scene.Events<ECS::RigidBodyComponent>().Unsubscribe(rigidBodyChangedSubscription);
	scene.Events<ECS::ColliderComponent>().Unsubscribe(colliderAddedSubscription);
	scene.Events<ECS::ColliderComponent>().Unsubscribe(colliderRemovedSubscription);
	scene.Events<ECS::ColliderComponent>().Unsubscribe(colliderChangedSubscription);
	scene.Events<ECS::TransformComponent>().Unsubscribe(transformChangedSubscription);
}

bool PhysicsSystem::addHingeConstraint(ECS::Entity first, ECS::Entity second, Vector3 worldAnchor,
	Vector3 worldAxis, Vector3 worldNormal, float maxFrictionTorque)
{
	if (!physics.system)
		return false;

	auto firstBody = bodies.find(first);
	auto secondBody = bodies.find(second);
	if (firstBody == bodies.end() || secondBody == bodies.end())
		return false;

	JPH::BodyID bodyIds[] = { firstBody->second, secondBody->second };
	JPH::Ref<JPH::TwoBodyConstraint> constraint;
	{
		JPH::BodyLockMultiWrite lock(physics.system->GetBodyLockInterface(), bodyIds, 2);
		JPH::Body* body1 = lock.GetBody(0);
		JPH::Body* body2 = lock.GetBody(1);
		if (!body1 || !body2)
			return false;

		JPH::HingeConstraintSettings settings;
		settings.mPoint1 = settings.mPoint2 = JPH::RVec3(worldAnchor.x, worldAnchor.y, worldAnchor.z);
		settings.mHingeAxis1 = settings.mHingeAxis2 = { worldAxis.x, worldAxis.y, worldAxis.z };
		settings.mNormalAxis1 = settings.mNormalAxis2 = { worldNormal.x, worldNormal.y, worldNormal.z };
		settings.mMaxFrictionTorque = maxFrictionTorque;
		constraint = settings.Create(*body1, *body2);
	}

	physics.system->AddConstraint(constraint);
	constraints.push_back({ first, second, std::move(constraint) });
	return true;
}

bool PhysicsSystem::setAngularVelocity(ECS::Entity entity, Vector3 velocity)
{
	if (!physics.system)
		return false;

	auto body = bodies.find(entity);
	if (body == bodies.end())
		return false;

	physics.system->GetBodyInterface().SetAngularVelocity(body->second, { velocity.x, velocity.y, velocity.z });
	return true;
}

bool PhysicsSystem::setCollisionGroup(ECS::Entity entity, const JPH::CollisionGroup& group)
{
	if (!physics.system)
		return false;

	auto body = bodies.find(entity);
	if (body == bodies.end())
		return false;

	JPH::BodyLockWrite lock(physics.system->GetBodyLockInterface(), body->second);
	if (!lock.Succeeded())
		return false;

	lock.GetBody().SetCollisionGroup(group);
	return true;
}

void PhysicsSystem::updatePhysics(float)
{
}

void PhysicsSystem::afterPhysics(float)
{
	if (!physics.system)
		return;

	auto& bodyInterface = physics.system->GetBodyInterface();
	publishingTransforms = true;

	for (const auto& [entity, bodyId] : bodies)
	{
		auto* rigidBody = scene.GetComponent<ECS::RigidBodyComponent>(entity);
		auto* transform = scene.GetComponent<ECS::TransformComponent>(entity);
		if (!rigidBody || !transform || rigidBody->motionType != ECS::PhysicsMotionType::Dynamic)
			continue;

		JPH::RVec3 position;
		JPH::Quat rotation;
		bodyInterface.GetPositionAndRotation(bodyId, position, rotation);
		transform->transformation.position = {
			static_cast<float>(position.GetX()),
			static_cast<float>(position.GetY()),
			static_cast<float>(position.GetZ()) };
		transform->transformation.orientation = {
			rotation.GetX(), rotation.GetY(), rotation.GetZ(), rotation.GetW() };
		scene.NotifyComponentChanged<ECS::TransformComponent>(entity);
	}

	publishingTransforms = false;
}

void PhysicsSystem::tryCreateBody(ECS::Entity entity)
{
	if (!physics.system || bodies.contains(entity))
		return;

	auto* rigidBody = scene.GetComponent<ECS::RigidBodyComponent>(entity);
	auto* collider = scene.GetComponent<ECS::ColliderComponent>(entity);
	auto* transform = scene.GetComponent<ECS::TransformComponent>(entity);
	if (!rigidBody || !collider || !transform)
		return;

	BodyParams params;
	params.friction = rigidBody->friction;
	params.restitution = rigidBody->restitution;
	params.linearDamping = rigidBody->linearDamping;
	params.angularDamping = rigidBody->angularDamping;
	params.mass = rigidBody->motionType == ECS::PhysicsMotionType::Dynamic ? rigidBody->mass : 0.0f;
	params.velocity = rigidBody->velocity;
	params.kinematic = rigidBody->motionType == ECS::PhysicsMotionType::Kinematic;

	JPH::BodyID bodyId;
	switch (collider->type)
	{
	case ECS::ColliderType::Box:
		bodyId = physics.createBox(collider->extents, transform->transformation, collider->offset, params);
		break;
	case ECS::ColliderType::Sphere:
		bodyId = physics.createSphere(collider->radius, transform->transformation, collider->offset, params);
		break;
	case ECS::ColliderType::Cylinder:
		bodyId = physics.createCylinder(collider->height, collider->radius, transform->transformation, collider->offset, params);
		break;
	case ECS::ColliderType::Convex:
		if (collider->model)
			bodyId = physics.createConvexBody(collider->model->positions, transform->transformation, params);
		break;
	case ECS::ColliderType::Mesh:
		if (collider->model && rigidBody->motionType == ECS::PhysicsMotionType::Static)
			bodyId = physics.createMeshBody(collider->model->positions, collider->model->indices, transform->transformation, params);
		break;
	}

	if (!bodyId.IsInvalid())
	{
		bodies.emplace(entity, bodyId);
		if (rigidBody->motionType == ECS::PhysicsMotionType::Dynamic)
			physics.registerDynamicBody(bodyId);
	}
}

void PhysicsSystem::removeBody(ECS::Entity entity)
{
	auto it = bodies.find(entity);
	if (it == bodies.end())
		return;

	removeConstraintsFor(entity);
	if (physics.system)
		physics.removeBody(it->second);
	bodies.erase(it);
}

void PhysicsSystem::removeConstraintsFor(ECS::Entity entity)
{
	for (auto it = constraints.begin(); it != constraints.end();)
	{
		if (it->body1 == entity || it->body2 == entity)
		{
			if (physics.system)
				physics.system->RemoveConstraint(it->constraint);
			it = constraints.erase(it);
		}
		else
			++it;
	}
}

void PhysicsSystem::rebuildBody(ECS::Entity entity)
{
	removeBody(entity);
	tryCreateBody(entity);
}

void PhysicsSystem::updateBodyTransform(ECS::Entity entity, ECS::TransformComponent& transform)
{
	if (publishingTransforms || !physics.system)
		return;

	auto it = bodies.find(entity);
	if (it == bodies.end())
		return;

	auto* rigidBody = scene.GetComponent<ECS::RigidBodyComponent>(entity);
	const JPH::EActivation activation = rigidBody && rigidBody->motionType != ECS::PhysicsMotionType::Static
		? JPH::EActivation::Activate
		: JPH::EActivation::DontActivate;
	physics.system->GetBodyInterface().SetPositionAndRotation(
		it->second,
		toPosition(transform.transformation.position),
		toRotation(transform.transformation.orientation),
		activation);
}
