#include "ArcadeMotorcycle.h"
#include "JoltPhysics/Jolt/Math/Math.h"
#include "JoltPhysics/Jolt/Physics/Collision/Shape/OffsetCenterOfMassShape.h"
#include "Physics/PhysicsManager.h"
#include "Managers/EntityRenderManager.h"
#include "Managers/PhysicsSystem.h"
#include "ECS/Components.h"
#include "Jolt/Physics/Collision/Shape/BoxShape.h"
#include "Jolt/Physics/Body/BodyCreationSettings.h"
#include "Jolt/Physics/Collision/GroupFilterTable.h"
#include "Jolt/Physics/Constraints/HingeConstraint.h"
#include "Scene/RenderEntity.h"
#include "Resources/Model/VertexBufferModel.h"
#include "Utils/Logger.h"

using namespace JPH;
#include "JoltPhysics/Samples/Layers.h"
#include "Jolt/Physics/Collision/RayCast.h"
#include "Jolt/Physics/Collision/CastResult.h"
#include "Jolt/Physics/PhysicsSystem.h"
#include "Jolt/Physics/Collision/Shape/CylinderShape.h"

ArcadeMotorcycle::ArcadeMotorcycle(PhysicsManager& p) : physics(p)
{
	physics.updaters.insert(this);
}

ArcadeMotorcycle::~ArcadeMotorcycle()
{
	physics.updaters.erase(this);
	if (motorcycleBody && physics.system)
		physics.removeBody(motorcycleBody->GetID());
	if (renderWorld)
	{
		if (graphics.chassis)
			renderWorld->removeEntity(graphics.chassis);
		for (RenderEntity* wheel : graphics.wheels)
			if (wheel)
				renderWorld->removeEntity(wheel);
	}
}

void ArcadeMotorcycle::initialize(RenderWorld& world, GraphicsResources& resources, ResourceUploadBatch& batch)
{
	renderWorld = &world;
	initializeGraphics(world, resources, batch);
	initializePhysics();
}

void ArcadeMotorcycle::setPositionOrientation(Vector3 position, Quaternion q)
{
	cachedPosition = position;
	graphics.suspensionInitialized = false;

	physics.system->GetBodyInterface().SetPositionAndRotation(motorcycleBody->GetID(), { position.x, position.y, position.z }, { q.x, q.y, q.z, q.w }, EActivation::DontActivate);
}

void ArcadeMotorcycle::detachAsWreck(ECS::Scene& scene, EntityRenderManager& entityRenderManager,
	::PhysicsSystem& physicsSystem, RenderWorld& world)
{
	if (!motorcycleBody || !physics.system)
		return;

	const auto bodyId = motorcycleBody->GetID();
	const Vec3 angularVelocity = motorcycleBody->GetAngularVelocity();
	const Quat bodyRotation = motorcycleBody->GetRotation();
	const Vec3 wheelAxis = bodyRotation.RotateAxisX();
	const Vec3 wheelNormal = bodyRotation.RotateAxisY();
	const auto chassisPosition = motorcycleBody->GetPosition();

	ObjectTransformation chassisTransform = graphics.chassis->getTransformation();
	chassisTransform.position = {
		static_cast<float>(chassisPosition.GetX()),
		static_cast<float>(chassisPosition.GetY()),
		static_cast<float>(chassisPosition.GetZ()) };
	chassisTransform.orientation = {
		bodyRotation.GetX(), bodyRotation.GetY(), bodyRotation.GetZ(), bodyRotation.GetW() };

	const ObjectTransformation wheelTransforms[] = {
		graphics.wheels[0]->getTransformation(),
		graphics.wheels[1]->getTransformation()
	};

	const auto createPart = [&](RenderEntity* source, const char* name,
		const ObjectTransformation& transformation, float mass, Vec3 partAngularVelocity)
	{
		VertexBufferModel* model = source->geometry.getModel();
		if (!model || !source->material)
			return ECS::Entity{};

		ECS::RenderComponent render;
		render.model = model;
		render.material = source->material;
		ECS::Entity entity = entityRenderManager.create(name, transformation, render);
		if (auto* renderEntity = entityRenderManager.getRenderEntity(entity))
			renderEntity->setFlag(RenderObjectFlag::NoVoxelization);

		ECS::RigidBodyComponent rigidBody;
		rigidBody.motionType = ECS::PhysicsMotionType::Dynamic;
		rigidBody.mass = mass;
		rigidBody.friction = 0.8f;
		rigidBody.restitution = 0.05f;
		rigidBody.linearDamping = 0.15f;
		rigidBody.angularDamping = 0.3f;
		const RVec3 point(transformation.position.x, transformation.position.y, transformation.position.z);
		const Vec3 velocity = motorcycleBody->GetPointVelocity(point);
		rigidBody.velocity = { velocity.GetX(), velocity.GetY(), velocity.GetZ() };
		scene.AddComponent(entity, rigidBody);

		ECS::ColliderComponent collider;
		collider.type = ECS::ColliderType::Convex;
		collider.model = model;
		scene.AddComponent(entity, collider);

		if (!physicsSystem.setAngularVelocity(entity,
			{ partAngularVelocity.GetX(), partAngularVelocity.GetY(), partAngularVelocity.GetZ() }))
		{
			scene.DestroyEntity(entity);
			return ECS::Entity{};
		}

		return entity;
	};

	const ECS::Entity chassis = createPart(graphics.chassis, "Motorcycle wreck chassis", chassisTransform, 210.0f, angularVelocity);
	const ECS::Entity frontWheel = createPart(graphics.wheels[0], "Motorcycle wreck front wheel", wheelTransforms[0], 20.0f,
		angularVelocity + wheelAxis * suspension[0].wheelAngularVelocity);
	const ECS::Entity rearWheel = createPart(graphics.wheels[1], "Motorcycle wreck rear wheel", wheelTransforms[1], 20.0f,
		angularVelocity + wheelAxis * suspension[1].wheelAngularVelocity);

	if (!scene.IsAlive(chassis) || !scene.IsAlive(frontWheel) || !scene.IsAlive(rearWheel))
	{
		if (scene.IsAlive(frontWheel))
			scene.DestroyEntity(frontWheel);
		if (scene.IsAlive(rearWheel))
			scene.DestroyEntity(rearWheel);
		if (scene.IsAlive(chassis))
			scene.DestroyEntity(chassis);
		Logger::logError("Failed to create motorcycle wreck physics");
		return;
	}

	Ref<GroupFilterTable> collisionFilter = new GroupFilterTable(3);
	collisionFilter->DisableCollision(0, 1);
	collisionFilter->DisableCollision(0, 2);
	const auto groupId = static_cast<CollisionGroup::GroupID>(chassis.index);
	if (!physicsSystem.setCollisionGroup(chassis, CollisionGroup(collisionFilter, groupId, 0))
		|| !physicsSystem.setCollisionGroup(frontWheel, CollisionGroup(collisionFilter, groupId, 1))
		|| !physicsSystem.setCollisionGroup(rearWheel, CollisionGroup(collisionFilter, groupId, 2)))
	{
		scene.DestroyEntity(frontWheel);
		scene.DestroyEntity(rearWheel);
		scene.DestroyEntity(chassis);
		Logger::logError("Failed to set motorcycle wreck collision groups");
		return;
	}

	const auto addWheelHinge = [&](ECS::Entity wheel, const ObjectTransformation& transform)
	{
		return physicsSystem.addHingeConstraint(chassis, wheel, transform.position,
			{ wheelAxis.GetX(), wheelAxis.GetY(), wheelAxis.GetZ() },
			{ wheelNormal.GetX(), wheelNormal.GetY(), wheelNormal.GetZ() }, 0.0f);
	};

	if (!addWheelHinge(frontWheel, wheelTransforms[0]) || !addWheelHinge(rearWheel, wheelTransforms[1]))
	{
		scene.DestroyEntity(frontWheel);
		scene.DestroyEntity(rearWheel);
		scene.DestroyEntity(chassis);
		Logger::logError("Failed to connect motorcycle wreck wheels");
		return;
	}

	physics.removeBody(bodyId);
	motorcycleBody = nullptr;
	world.removeEntity(graphics.chassis);
	world.removeEntity(graphics.wheels[0]);
	world.removeEntity(graphics.wheels[1]);
	graphics.chassis = nullptr;
	graphics.wheels[0] = nullptr;
	graphics.wheels[1] = nullptr;
}

void ArcadeMotorcycle::initializeGraphics(RenderWorld& world, GraphicsResources& resources, ResourceUploadBatch& batch)
{
	{
		//auto model = resources.models.getCoreModel("centeredBox.mesh");
		auto model = resources.models.getCoreModel("headingBox.mesh");
		auto material = resources.materials.getMaterial("Red");

		auto ent = world.createEntity();
		ent->geometry.fromModel(*model);
		ent->material = material;
		ent->setFlag(RenderObjectFlag::NoVoxelization);

		graphics.chassis = ent;
		graphics.chassis->setScale(Vector3(0.4f, 0.6f, 0.8f));
	}

	{
		auto model = resources.models.getCoreModel("wheel.mesh");
		auto material = resources.materials.getMaterial("Tire");

		for (int i = 0; i < 2; i++)
		{
			auto ent = world.createEntity();
			ent->geometry.fromModel(*model);
			ent->material = material;
			ent->setFlag(RenderObjectFlag::NoVoxelization);

			graphics.wheels[i] = ent;
		}
	}
}

void ArcadeMotorcycle::initializePhysics()
{
	BodyInterface& bi = physics.system->GetBodyInterface();

	RefConst<Shape> shape =
		new OffsetCenterOfMassShape(
			new BoxShape(Vec3(0.35f, 0.25f, 0.9f)),
			Vec3(0, -0.4f, 0));

	BodyCreationSettings settings(
		shape,
		RVec3(0, 5, 0),
		Quat::sIdentity(),
		EMotionType::Dynamic,
		Layers::MOVING);

	settings.mOverrideMassProperties = EOverrideMassProperties::CalculateInertia;
	settings.mMassPropertiesOverride.mMass = motorcycleMass;

	settings.mLinearDamping = 0.1f;
	settings.mAngularDamping = 1.0f;

	motorcycleBody = bi.CreateBody(settings);

	bi.AddBody(motorcycleBody->GetID(), EActivation::Activate);
}

void ArcadeMotorcycle::update(float delta)
{
	updateGraphics(delta);
}

void ArcadeMotorcycle::updatePhysics(float delta)
{
	// Jolt only clears accumulated forces on bodies that are being simulated.
	if (!motorcycleBody || !motorcycleBody->IsActive())
		return;

	cachePhysicsState();

	updateGrounding(delta);

	applyStabilization(delta);

	applyDrive(delta);

	applySteering(delta);

	applyTraction(delta);
	applyGroundAdhesion(delta);

	applyDrag(delta);
	applyLowSpeedGrip(delta);

	clampVelocities();
}

void ArcadeMotorcycle::cachePhysicsState()
{
	frame.position =
		motorcycleBody->GetPosition();

	frame.rotation =
		motorcycleBody->GetRotation();

	frame.forward =
		frame.rotation.RotateAxisZ();

	frame.right =
		frame.rotation.RotateAxisX();

	frame.up =
		frame.rotation.RotateAxisY();

	frame.linearVelocity =
		motorcycleBody->GetLinearVelocity();

	frame.angularVelocity =
		motorcycleBody->GetAngularVelocity();
}

void ArcadeMotorcycle::updateGrounding(float delta)
{
	updateSuspensionProbe(
		0,
		Vec3(localFrontProbe.x, localFrontProbe.y, localFrontProbe.z),
		delta);

	updateSuspensionProbe(
		1,
		Vec3(localRearProbe.x, localRearProbe.y, localRearProbe.z),
		delta);

	frame.grounded =
		suspension[0].grounded &&
		suspension[1].grounded;
}

void ArcadeMotorcycle::applyStabilization(float delta)
{
	if (!frame.grounded)
		return;

	float steerInput =
		right - left;

	float speed =
		abs(frame.linearVelocity.Dot(frame.forward));

	float speedFactor =
		Clamp(speed / 20.0f, 0.0f, 1.0f);

	float targetLean =
		-steerInput *
		DegreesToRadians(maxLeanAngle) *
		speedFactor;

	Quat leanRot =
		Quat::sRotation(
			frame.forward,
			targetLean);

	Vec3 targetUp =
		leanRot * getGroundNormal();

	Vec3 axis =
		frame.up.Cross(targetUp);

	Vec3 pitchRollAV =
		frame.angularVelocity -
		targetUp *
		frame.angularVelocity.Dot(targetUp);

	float highSpeedCorrection =
		std::lerp(1.0f, 0.45f, speedFactor);

	float highSpeedDamping =
		std::lerp(1.0f, 0.25f, speedFactor);

	Vec3 torque =
		axis * uprightStrength * highSpeedCorrection
		- pitchRollAV * uprightDamping * highSpeedDamping;

	motorcycleBody->AddTorque(torque);
}

void ArcadeMotorcycle::clampVelocities()
{
	Vec3 av =
		motorcycleBody->GetAngularVelocity();

	float avLen = av.Length();

	if (avLen > angularClamp)
	{
		av = av / avLen * angularClamp;

		motorcycleBody->SetAngularVelocity(av);
	}

	Vec3 lv =
		motorcycleBody->GetLinearVelocity();

	float speed = lv.Length();
	float speedLimit = turbo ? turboMaxSpeed : maxSpeed;

	if (speed > speedLimit)
	{
		lv = lv.Normalized() * speedLimit;

		motorcycleBody->SetLinearVelocity(lv);
	}
}

void ArcadeMotorcycle::applyDrive(float delta)
{
	if (!frame.grounded)
		return;

	float forwardSpeed =
		frame.linearVelocity.Dot(frame.forward);
	float speedLimit = turbo ? turboMaxSpeed : maxSpeed;

	float speedFactor =
		1.0f -
		Clamp(forwardSpeed / speedLimit, 0.0f, 1.0f);

	float driveForce =
		engineForce * speedFactor;

	if (turbo && mForward > 0.0f)
		driveForce *= turboForceMultiplier;

	RVec3 rearPos =
		frame.position +
		RVec3(frame.rotation * Vec3(0, 0, -0.9f));

	motorcycleBody->AddForce(
		frame.forward * mForward * driveForce,
		rearPos);

	RVec3 frontPos =
		frame.position +
		RVec3(frame.rotation * Vec3(0, 0, 0.9f));

	Vec3 velocity =
		motorcycleBody->GetLinearVelocity();

	Vec3 forwardVelocity =
		frame.forward * forwardSpeed;

	motorcycleBody->AddForce(
		-forwardVelocity * brakeForce * mBrake,
		frontPos);

	if (frame.grounded)
	{
		suspension[1].wheelAngularVelocity +=
			mForward * 45.0f * delta;
	}

	float slip =
		abs(mForward) *
		engineForce *
		0.01f;

	suspension[1].wheelAngularVelocity +=
		slip * delta;

	suspension[1].wheelAngularVelocity =
		std::lerp(
			suspension[1].wheelAngularVelocity,
			0.0f,
			delta * 2.5f);
}

void ArcadeMotorcycle::applySteering(float delta)
{
	float targetSteer =
		right - left;

	steerCurrent = std::lerp(
		steerCurrent,
		targetSteer,
		std::clamp(delta * 8.0f,0.f, 1.f));

	const Vec3 yawAxis =
		frame.grounded ? getGroundNormal() : frame.up;

	const float forwardSpeed = frame.linearVelocity.Dot(frame.forward);
	const float speed = abs(forwardSpeed);

	// Kinematic bicycle model: yaw rate follows speed and steering angle,
	// so the rear wheel tracks behind the front instead of the bike spinning around its center.
	const float speedRatio =
		Clamp(speed / maxSteerSpeed, 0.0f, 1.0f);

	const float steerAngle =
		DegreesToRadians(std::lerp(maxSteerAngle, highSpeedSteerAngle, speedRatio));

	float targetYawRate =
		steerCurrent * forwardSpeed * tan(steerAngle) / wheelBase;

	const float frictionScale =
		Clamp(getGroundFriction() / 0.5f, 0.5f, 2.0f);

	const float maxGripYawRate =
		maxLateralAcceleration * frictionScale / max(speed, 1.0f);

	targetYawRate =
		Clamp(targetYawRate, -maxGripYawRate, maxGripYawRate);

	const float yawRate =
		frame.angularVelocity.Dot(yawAxis);

	float response =
		steerResponse;

	if (!frame.grounded)
		response *= 0.15f;

	const float yawAcceleration =
		(targetYawRate - yawRate) * min(response, 1.0f / delta);

	const float inverseYawInertia =
		yawAxis.Dot(motorcycleBody->GetInverseInertia().Multiply3x3(yawAxis));

	if (inverseYawInertia > 0.0f)
	{
		motorcycleBody->AddTorque(
			yawAxis * (yawAcceleration / inverseYawInertia));
	}
}

void ArcadeMotorcycle::applyDrag(float delta)
{
	Vec3 velocity =
		motorcycleBody->GetLinearVelocity();

	float forwardSpeed =
		velocity.Dot(frame.forward);

	Vec3 forwardVelocity =
		frame.forward * forwardSpeed;

	motorcycleBody->AddForce(
		-forwardVelocity * forwardDrag);

	if (abs(mForward) < 0.01f)
	{
		motorcycleBody->AddForce(
			-forwardVelocity * coastDrag);
	}

	if (frame.grounded)
	{
		Vec3 lateralVelocity =
			frame.right *
			velocity.Dot(frame.right);

		motorcycleBody->AddForce(
			-lateralVelocity *
			lateralDrag);
	}
}

void ArcadeMotorcycle::applyLowSpeedGrip(float delta)
{
	if (!frame.grounded)
		return;

	const Vec3 normal = getGroundNormal();
	const Vec3 velocity = motorcycleBody->GetLinearVelocity();
	const Vec3 surfaceVelocity = velocity - normal * velocity.Dot(normal);
	const float gripBlend = 1.0f - Clamp(surfaceVelocity.Length() - tractionMinSpeed, 0.0f, 1.0f);
	if (gripBlend <= 0.0f)
		return;

	const Vec3 appliedForce = motorcycleBody->GetAccumulatedForce();
	const Vec3 totalForce = appliedForce + physics.system->GetGravity() * motorcycleMass;
	const Vec3 surfaceForce = totalForce - normal * totalForce.Dot(normal);

	// Stop tangential motion, including drift caused by gravity or leaned suspension.
	Vec3 gripForce = -surfaceVelocity * (motorcycleMass / delta) - surfaceForce;
	if (abs(mForward) >= 0.01f)
	{
		const Vec3 forward = (frame.forward - normal * frame.forward.Dot(normal)).NormalizedOr(frame.forward);
		gripForce -= forward * gripForce.Dot(forward);
	}

	const float normalForce = max(0.0f, appliedForce.Dot(normal));
	const float maxGripForce = max(0.0f, getGroundFriction()) * normalForce;
	const float forceLength = gripForce.Length();
	if (forceLength > maxGripForce)
		gripForce *= maxGripForce / forceLength;

	motorcycleBody->AddForce(gripForce * gripBlend);
}

void ArcadeMotorcycle::applyTraction(float delta)
{
	if (!frame.grounded)
		return;

	Vec3 groundNormal = getGroundNormal();

	float slopeDot =
		groundNormal.Dot(Vec3::sAxisY());

	float speed =
		frame.linearVelocity.Length();

	float speedFactor =
		Clamp(speed / 12.0f, 0.0f, 1.0f);

	float slopeTraction =
		Clamp(
			(slopeDot - 0.25f) / 0.75f,
			0.0f,
			1.0f);

	float tractionScale =
		std::lerp(
			slopeTraction,
			1.0f,
			speedFactor);

	tractionScale *=
		Clamp(
			getGroundFriction() / 0.5f,
			0.5f,
			2.0f);


	Vec3 velocity =
		motorcycleBody->GetLinearVelocity();

	speed =
		velocity.Length();

	if (speed < tractionMinSpeed)
		return;

	Vec3 groundForward =
		frame.forward -
		groundNormal * frame.forward.Dot(groundNormal);

	groundForward =
		groundForward.NormalizedOr(frame.forward);

	const Vec3 groundRight =
		groundNormal.Cross(groundForward).NormalizedOr(frame.right);

	// Grip is evaluated at the rear contact patch, so the rear follows the heading
	// while the front carves the turn.
	const RVec3 rearContact =
		frame.position +
		RVec3(frame.rotation * Vec3(localRearProbe.x, localRearProbe.y, localRearProbe.z));

	const float rearLateralSpeed =
		motorcycleBody->GetPointVelocity(rearContact).Dot(groundRight);

	// Centripetal feed-forward turns the velocity together with the heading,
	// the feedback term removes any remaining rear slip.
	const float centripetalAcceleration =
		velocity.Dot(groundForward) *
		motorcycleBody->GetAngularVelocity().Dot(groundNormal);

	const float maxCorrection =
		maxLateralAcceleration * tractionScale;

	const float lateralCorrection =
		Clamp(
			centripetalAcceleration - rearLateralSpeed * min(tractionStrength, 1.0f / delta),
			-maxCorrection,
			maxCorrection);

	Vec3 gripForce =
		groundRight *
		lateralCorrection *
		motorcycleMass;

	// The center of mass moves slightly inward of the heading while the rear tracks,
	// so grip may only bend or slow the velocity, never push it forward.
	const Vec3 surfaceVelocity =
		velocity - groundNormal * velocity.Dot(groundNormal);

	const Vec3 travelDirection =
		surfaceVelocity.NormalizedOr(Vec3::sZero());

	const float alongTravel =
		gripForce.Dot(travelDirection);

	if (alongTravel > 0.0f)
		gripForce -= travelDirection * alongTravel;

	motorcycleBody->AddForce(gripForce);
}

void ArcadeMotorcycle::applyGroundAdhesion(float delta)
{
	if (!frame.grounded)
		return;

	float speed =
		abs(frame.linearVelocity.Dot(frame.forward));

	float adhesionAcceleration =
		min(
			speed * speed * groundAdhesion,
			maxGroundAdhesionAcceleration);

	motorcycleBody->AddForce(
		-getGroundNormal() *
		adhesionAcceleration *
		motorcycleMass);
}

void ArcadeMotorcycle::updateSuspensionProbe(int index, const Vec3& localPos, float delta)
{
	BodyInterface& bi = physics.system->GetBodyInterface();

	Quat rot = motorcycleBody->GetRotation();

	Vec3 up = rot.RotateAxisY();

	RVec3 worldPos =
		motorcycleBody->GetPosition() +
		RVec3(rot * localPos);

	RVec3 wheelPos =
		worldPos -
		up * (hoverHeight - 0.65f - suspension[index].compression);

	suspension[index].worldPosition =
		wheelPos;

	float groundDrivenSpin =
		frame.linearVelocity.Dot(frame.forward)
		/ wheelRadius;

	suspension[index].wheelAngularVelocity =
		std::lerp(
			suspension[index].wheelAngularVelocity,
			groundDrivenSpin,
			delta * 3.0f);

	suspension[index].wheelSpin +=
		suspension[index].wheelAngularVelocity *
		delta;

	Quat spinRot =
		Quat::sRotation(
			Vec3::sAxisX(),
			suspension[index].wheelSpin);

	float steerVisual = 0.0f;

	if (index == 0)
	{
		steerVisual =
			steerCurrent *
			DegreesToRadians(25.0f);
	}

	Quat steerRot =
		Quat::sRotation(
			Vec3::sAxisY(),
			steerVisual);

	suspension[index].wheelRotation =
		frame.rotation *
		steerRot *
		spinRot;

	float rayLength = hoverHeight * 2.0f;

	RRayCast ray(
		worldPos + up * 0.3f,
		-up * rayLength);

	RayCastResult hit;

	IgnoreSingleBodyFilter ignore(
		motorcycleBody->GetID());

	suspension[index].grounded = false;
	suspension[index].compression = 0.0f;

	if (physics.system->GetNarrowPhaseQuery().CastRay(
		ray,
		hit,
		{}, {},
		ignore))
	{
		float distance = hit.mFraction * rayLength;

		float compression =
			hoverHeight - distance;

		compression = max(0.0f, compression);

		if (compression > 0.0f)
		{
			suspension[index].grounded = true;

			suspension[index].compression =
				compression;

			suspension[index].contactPoint =
				ray.GetPointOnRay(hit.mFraction);

			Vec3 contactNormal = Vec3::sAxisY();

			{
				BodyLockRead lock(
					physics.system->GetBodyLockInterface(),
					hit.mBodyID);

				if (lock.Succeeded())
				{
					const Body& body = lock.GetBody();
					suspension[index].surfaceFriction = body.GetFriction();

					RVec3 hitPos =
						ray.GetPointOnRay(hit.mFraction);

					contactNormal =
						body.GetWorldSpaceSurfaceNormal(
							hit.mSubShapeID2,
							hitPos);
				}
			}

			suspension[index].contactNormal =
				contactNormal;

			Vec3 velocity =
				motorcycleBody->GetPointVelocity(worldPos);

			float verticalVel =
				velocity.Dot(up);

			float force =
				compression * springStrength
				- verticalVel * springDamping;

			// Only the normal part acts on the bike; sideways forces come from tire grip,
			// otherwise a leaned spring pushes the bike along and speeds it up in turns.
			motorcycleBody->AddForce(
				contactNormal * (force * max(0.0f, up.Dot(contactNormal))),
				worldPos);
		}
	}
}

Vec3 ArcadeMotorcycle::getGroundNormal() const
{
	Vec3 normal = Vec3::sZero();

	int count = 0;

	for (int i = 0; i < 2; ++i)
	{
		if (suspension[i].grounded)
		{
			normal += suspension[i].contactNormal;
			count++;
		}
	}

	if (count == 0)
		return Vec3::sAxisY();

	return normal.Normalized();
}

float ArcadeMotorcycle::getGroundFriction() const
{
	float friction = 0.0f;
	int count = 0;

	for (int i = 0; i < 2; ++i)
	{
		if (suspension[i].grounded)
		{
			friction += suspension[i].surfaceFriction;
			count++;
		}
	}

	return count > 0 ? friction / count : 0.5f;
}

std::vector<float> bikeDistances;

void smoothDamped(Vector3& value, Vector3& velocity, const Vector3& target, float smoothTime, float dt)
{
	float omega = 2.0f / smoothTime;
	float x = omega * dt;
	float exp = 1.0f / (1.0f + x + 0.48f * x * x + 0.235f * x * x * x);

	Vector3 change = value - target;
	Vector3 temp = (velocity + change * omega) * dt;
	velocity = (velocity - temp * omega) * exp;
	value = target + (change + temp) * exp;
}

void ArcadeMotorcycle::updateGraphics(float dt)
{
	Vec3 pos = motorcycleBody->GetPosition();
	Quat rot = motorcycleBody->GetRotation();

	Quaternion q(
		rot.GetX(),
		rot.GetY(),
		rot.GetZ(),
		rot.GetW());

	auto p = Vector3(
		pos.GetX(),
		pos.GetY(),
		pos.GetZ());

	cachedVelocity = p - cachedPosition;
	bikeDistances.push_back(cachedVelocity.Length());

	// Apply smoothing to cached camera position
	// tau = smoothing time constant in seconds (0.05�0.15 is typical)
	float tau = 0.08f;
	float smooth = 1.0f - expf(-dt / tau);
// 	const float smooth = 0.3f;
	cachedPosition += (p - cachedPosition) * smooth;

	graphics.chassis->setPositionOrientation(
		cachedPosition,
		q);

	Vec3 forward =
		motorcycleBody->GetRotation().RotateAxisZ();

	cachedDirection = Vector3(forward.GetX(), forward.GetY(), forward.GetZ());

	const Vector3 localProbes[] = { localFrontProbe, localRearProbe };
	for (int i = 0; i < 2; ++i)
	{
		auto& s = suspension[i];

		float& compression = graphics.wheelCompression[i];
		if (!graphics.suspensionInitialized)
			compression = s.compression;
		else
			compression += (s.compression - compression) * smooth;

		const Vector3& probe = localProbes[i];
		const Vec3 wheelOffset = rot * Vec3(
			probe.x,
			probe.y - (hoverHeight - 0.65f - compression),
			probe.z);

		Vector3 pos = cachedPosition + Vector3(
			wheelOffset.GetX(),
			wheelOffset.GetY(),
			wheelOffset.GetZ());


		Quat rot = s.wheelRotation;

		Quaternion q(
			rot.GetX(),
			rot.GetY(),
			rot.GetZ(),
			rot.GetW());

		graphics.wheels[i]->setPositionOrientation(
			pos,
			q);

		graphics.wheels[i]->setScale(
			Vector3(0.2f, 0.35f, 0.35f));
	}
	graphics.suspensionInitialized = true;
}

/*
void ArcadeMotorcycle::updateGraphics(float deltaTime)
{
	Vec3 bodyPos =
		motorcycleBody->GetPosition();

	Quat bodyRot =
		motorcycleBody->GetRotation();

	Vector3 physicsPosition(
		bodyPos.GetX(),
		bodyPos.GetY(),
		bodyPos.GetZ());

	Quaternion physicsRotation(
		bodyRot.GetX(),
		bodyRot.GetY(),
		bodyRot.GetZ(),
		bodyRot.GetW());

	float positionSharpness = 12.0f;
	float rotationSharpness = 14.0f;

	float posAlpha =
		std::clamp(
			deltaTime * positionSharpness,
			0.0f,
			1.0f);

	float rotAlpha =
		std::clamp(
			deltaTime * rotationSharpness,
			0.0f,
			1.0f);

	visualPosition =
		Vector3::Lerp(
			visualPosition,
			physicsPosition,
			posAlpha);

	cachedPosition =
		visualPosition;

	visualRotation =
		Quaternion::Slerp(
			visualRotation,
			physicsRotation,
			rotAlpha);

	graphics.chassis->setPositionOrientation(
		visualPosition,
		visualRotation);

	Vec3 forward =
		motorcycleBody->GetRotation().RotateAxisZ();

	cachedDirection = Vector3::UnitZ * visualRotation;



	for (int i = 0; i < 2; ++i)
	{
		auto& s = suspension[i];

		Vector3 wheelPos(
			visualPosition.x + s.worldPosition.GetX(),
			visualPosition.y + s.worldPosition.GetY(),
			visualPosition.z + s.worldPosition.GetZ());

		Quat wheelRot =
			s.wheelRotation;

		Quaternion q(
			wheelRot.GetX(),
			wheelRot.GetY(),
			wheelRot.GetZ(),
			wheelRot.GetW());

		graphics.wheels[i]->setPositionOrientation(
			wheelPos,
			q);

		graphics.wheels[i]->setScale(
			Vector3(0.2f, 0.35f, 0.35f));
	}
}*/

bool ArcadeMotorcycle::keyPressed(int key)
{
	switch (key)
	{
	case 'Z':
		mBrake = 1.0f;
		break;
	case 'W':
		mForward = 1.0f;
		break;
	case 'S':
		mForward = -1.0f;
		break;
	case 'A':
		left = 1.0f;
		break;
	case 'D':
		right = 1.0f;
		break;
	case VK_SHIFT:
		turbo = true;
		break;
	default:
		return false;
	}

	if (motorcycleBody && physics.system)
		physics.system->GetBodyInterface().ActivateBody(motorcycleBody->GetID());

	return true;
}

bool ArcadeMotorcycle::keyReleased(int key)
{
	switch (key)
	{
	case 'Z':
		mBrake = 0.0f;
		break;
	case 'W':
		mForward = 0.0f;
		break;
	case 'S':
		mForward = 0.0f;
		break;
	case 'A':
		left = 0.0f;
		break;
	case 'D':
		right = 0.0f;
		break;
	case VK_SHIFT:
		turbo = false;
		break;
	default:
		return false;
	}

	return true;
}

Vector3 ArcadeMotorcycle::getPosition() const
{
	return cachedPosition;
}

Vector3 ArcadeMotorcycle::getDirection() const
{
	return cachedDirection;
}

Vector3 ArcadeMotorcycle::getVelocity() const
{
	return cachedVelocity;
}
