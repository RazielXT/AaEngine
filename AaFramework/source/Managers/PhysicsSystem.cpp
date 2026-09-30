#include "PhysicsSystem.h"
#include "../Physics/PhysicsManager.h"
#include "Resources/Model/VertexBufferModel.h"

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
	physics.updaters.erase(this);
	scene.Events<ECS::RigidBodyComponent>().Unsubscribe(rigidBodyAddedSubscription);
	scene.Events<ECS::RigidBodyComponent>().Unsubscribe(rigidBodyRemovedSubscription);
	scene.Events<ECS::RigidBodyComponent>().Unsubscribe(rigidBodyChangedSubscription);
	scene.Events<ECS::ColliderComponent>().Unsubscribe(colliderAddedSubscription);
	scene.Events<ECS::ColliderComponent>().Unsubscribe(colliderRemovedSubscription);
	scene.Events<ECS::ColliderComponent>().Unsubscribe(colliderChangedSubscription);
	scene.Events<ECS::TransformComponent>().Unsubscribe(transformChangedSubscription);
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

	if (physics.system)
		physics.removeBody(it->second);
	bodies.erase(it);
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
