#include "Birds.h"

#include "Managers/AnimationSystem.h"
#include "Managers/EntityRenderManager.h"
#include "Resources/GraphicsResources.h"
#include "Resources/Model/VertexBufferModel.h"
#include "Utils/Logger.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <string>

namespace
{
	constexpr float TakeOffClipDuration = 0.5f;
	constexpr float LandingClipDuration = 0.8f;
	constexpr float IdleRareClipDuration = 0.67f;
	constexpr float TakeOffDuration = 1.6f;

	// Default per-clip playback speeds compensating for uniform glTF export timing.
	std::map<std::string, float, std::less<>> defaultClipSpeeds()
	{
		return {
			{ "flight", 1.33f },
			{ "takeoff", 1.93f },
			{ "landing", 1.67f },
			{ "idle", 1.67f },
			{ "walking", 0.67f },
		};
	}

	float clipDuration(const VertexBufferModel& model, const ECS::AnimationComponent* animation, std::string_view name, float fallback)
	{
		const auto* skeleton = model.skinning ? model.skinning->skeleton.get() : nullptr;
		const auto* clip = skeleton ? skeleton->findClip(name) : nullptr;
		if (!clip || clip->duration <= 0.0f)
			return fallback;

		const float speed = animation ? AnimationSystem::getClipSpeed(*animation, name) : 1.0f;
		return clip->duration / std::max(speed, 0.01f);
	}

	float wrapAngle(float angle)
	{
		return std::remainder(angle, DirectX::XM_2PI);
	}

	Vector3 headingDirection(float yaw)
	{
		return { std::sin(yaw), 0, std::cos(yaw) };
	}

	Vector3 horizontal(Vector3 v)
	{
		v.y = 0;
		return v;
	}

	Vector3 catmullRomTangent(const std::array<Vector3, 4>& p, float t)
	{
		return 0.5f * ((p[2] - p[0])
			+ 2.0f * t * (2.0f * p[0] - 5.0f * p[1] + 4.0f * p[2] - p[3])
			+ 3.0f * t * t * (3.0f * p[1] - p[0] - 3.0f * p[2] + p[3]));
	}

	Vector3 bezier(const std::array<Vector3, 4>& p, float t)
	{
		const float s = 1 - t;
		return p[0] * (s * s * s) + p[1] * (3 * s * s * t) + p[2] * (3 * s * t * t) + p[3] * (t * t * t);
	}
}

void Birds::loadResources(GraphicsResources& resources, DirectX::ResourceUploadBatch& batch, ID3D12Device&)
{
	model = resources.models.getModel("meshes/animatedCrow.gltf", batch);
	material = resources.materials.getMaterial("bird", batch);

	if (!model || !material)
		Logger::logError("Missing crow model or bird material");
}

std::unique_ptr<Creature> Birds::spawn(Vector3 position, const WildlifeContext& context)
{
	const auto& settings = context.settings.bird;
	if (!model || !material)
		return nullptr;

	const auto ground = context.world.findGround(position);
	if (!ground)
		return nullptr;

	const bool flying = getRandomFloat01() < settings.flyingSpawnChance;
	if (!flying && (!context.world.findSuitableGround(position, settings.maxSlopeDegrees)
		|| findThreat(ground->position, settings.spookDistance * 2, context)))
		return nullptr;

	auto bird = std::make_unique<Bird>();
	bird->home = ground->position;
	bird->position = ground->position;
	bird->yaw = getRandomFloat(-DirectX::XM_PI, DirectX::XM_PI);
	bird->groundTime = getRandomFloat(settings.minGroundTime, settings.maxGroundTime);
	// Offsets otherwise identical flocks.
	bird->baseAnimationSpeed = getRandomFloat(0.9f, 1.1f);

	if (flying)
		bird->position.y = ground->position.y + getRandomFloat(settings.minFlightHeight, settings.maxFlightHeight);

	ObjectTransformation transform;
	transform.position = bird->position;
	transform.orientation = Quaternion::CreateFromYawPitchRoll(bird->yaw, 0, 0);
	transform.scale = Vector3(settings.scale);

	ECS::RenderComponent render;
	render.model = model;
	render.material = material;
	bird->entity = context.renderManager.create("Bird", transform, render, context.parent);

	if (auto* entity = context.renderManager.getRenderEntity(bird->entity))
	{
		entity->setFlag(RenderObjectFlag::NoVoxelization);
		entity->setFlag(RenderObjectFlag::NoShadowCascade3);
	}

	bird->clip = flying ? "flight" : "idle";
	ECS::AnimationComponent animation;
	animation.clip = bird->clip;
	animation.speed = bird->baseAnimationSpeed;
	animation.clipSpeeds = defaultClipSpeeds();
	context.scene.AddComponent(bird->entity, animation);

	if (flying)
		startFlying(*bird, bird->position, headingDirection(bird->yaw), context);
	else
		startIdle(*bird, context);

	return bird;
}

void Birds::update(Creature& creature, const WildlifeContext& context)
{
	auto& bird = static_cast<Bird&>(creature);
	const float dt = context.deltaTime;
	bird.clipTimer += dt;

	if (bird.state == State::Idle || bird.state == State::Walking || bird.state == State::Landing)
	{
		// A landing bird only cares once it gets close to the player.
		if (const auto* threat = findThreat(bird.position, context.settings.bird.spookDistance, context))
			startTakeOff(bird, threat, context);
	}

	switch (bird.state)
	{
	case State::Flying:
		updateFlying(bird, context);
		break;

	case State::Landing:
		updateLanding(bird, context);
		break;

	case State::TakeOff:
	{
		bird.progress = std::min(1.0f, bird.progress + dt / TakeOffDuration);
		const float takeoffClipDuration = model
			? clipDuration(*model, context.scene.GetComponent<ECS::AnimationComponent>(bird.entity), "takeoff", TakeOffClipDuration)
			: TakeOffClipDuration;
		if (bird.progress * TakeOffDuration > takeoffClipDuration)
			setClip(bird, "flight", true, context, 2.0f);

		const float t = bird.progress;
		const Vector3 next = bezier(bird.approach, t * t * 0.4f + t * 0.6f);
		orient(bird, next - bird.position, 0.6f, context);
		bird.position = next;

		if (bird.progress >= 1)
		{
			const Vector3 end = bird.approach[3];
			startFlying(bird, end, horizontal(end - bird.approach[2]), context);
		}
		break;
	}

	case State::Idle:
		bird.timer -= dt;
		bird.groundTime -= dt;
		orient(bird, headingDirection(bird.yaw), 0, context);
		if (bird.groundTime <= 0)
			startTakeOff(bird, nullptr, context);
		else if (bird.timer <= 0)
		{
			const float choice = getRandomFloat01();
			if (choice < 0.55f)
				startWalking(bird, context);
			else if (choice < 0.75f && bird.clip == "idle")
			{
				setClip(bird, "idleRare", false, context);
				bird.timer = model
					? clipDuration(*model, context.scene.GetComponent<ECS::AnimationComponent>(bird.entity), "idleRare", IdleRareClipDuration)
					: IdleRareClipDuration;
			}
			else
				startIdle(bird, context);
		}
		break;

	case State::Walking:
		updateWalking(bird, context);
		break;
	}

	apply(bird, context);
}

void Birds::startFlying(Bird& bird, Vector3 position, Vector3 direction, const WildlifeContext& context) const
{
	const auto& settings = context.settings.bird;
	direction.Normalize();

	bird.state = State::Flying;
	bird.progress = 0;
	bird.flightTime = 0;
	bird.speed = settings.mediumSpeed;
	bird.position = position;

	auto& p = bird.waypoints;
	p[1] = position;
	p[2] = nextWaypoint(bird, p[1], direction, context);
	p[3] = nextWaypoint(bird, p[2], horizontal(p[2] - p[1]), context);
	// Mirrored so the path starts heading along the requested direction.
	p[0] = p[2] - direction * Vector3::Distance(p[1], p[2]) * 2.0f;
}

Vector3 Birds::nextWaypoint(const Bird& bird, Vector3 from, Vector3 heading, const WildlifeContext& context) const
{
	const auto& settings = context.settings.bird;
	const bool placed = bird.spawner != ECS::Entity{};
	// Keeps the flock around its spawner, or around the camera otherwise.
	const Vector3 center = placed ? bird.home : context.viewer;
	const float range = placed ? std::max(bird.range, 25.0f) : settings.spawn.maxSpawnDistance;

	constexpr float MaxTurnAngle = XMConvertToRadians(55.0f);
	constexpr float WanderSpread = 0.65f;
	constexpr float BlockedSpread = 1.1f;

	const float currentYaw = heading.LengthSquared() > 1e-4f ? std::atan2(heading.x, heading.z) : bird.yaw;
	const Vector3 toCenter = horizontal(center - from);
	const bool returning = toCenter.Length() > range;
	// Steer back toward center in bounded steps instead of snapping around.
	const float targetYaw = returning
		? wrapAngle(currentYaw + std::clamp(wrapAngle(std::atan2(toCenter.x, toCenter.z) - currentYaw), -MaxTurnAngle, MaxTurnAngle))
		: currentYaw;

	for (int attempt = 0; attempt < 8; attempt++)
	{
		// Widen the search moderately after a few blocked attempts without allowing instant U-turns.
		const float maxTurn = attempt < 4 ? MaxTurnAngle : BlockedSpread;
		const float yaw = attempt < 4
			? targetYaw + (returning ? getRandomFloat(-0.25f, 0.25f) : getRandomFloat(-WanderSpread, WanderSpread))
			: currentYaw + getRandomFloat(-BlockedSpread, BlockedSpread);
		const float turn = std::clamp(wrapAngle(yaw - currentYaw), -maxTurn, maxTurn);
		const float distance = getRandomFloat(18, 32);
		Vector3 candidate = from + headingDirection(currentYaw + turn) * distance;

		const auto ground = context.world.findGround(candidate);
		if (!ground)
			continue;

		const float height = ground->position.y + getRandomFloat(settings.minFlightHeight, settings.maxFlightHeight);
		candidate.y = std::clamp(height, from.y - distance * 0.4f, from.y + distance * 0.4f);
		candidate.y = std::max(candidate.y, ground->position.y + settings.minFlightHeight * 0.5f);

		if (context.world.isPathClear(from, candidate))
			return candidate;
	}

	// Climb out of whatever blocks the way.
	return from + headingDirection(currentYaw) * 12.0f + Vector3(0, 10, 0);
}

void Birds::updateFlying(Bird& bird, const WildlifeContext& context) const
{
	const auto& settings = context.settings.bird;
	const float dt = context.deltaTime;
	auto& p = bird.waypoints;
	bird.flightTime += dt;

	const float length = catmullRomTangent(p, bird.progress).Length();
	bird.progress += bird.speed * dt / std::max(length, 1.0f);

	if (bird.progress >= 1)
	{
		bird.progress = std::min(bird.progress - 1, 0.5f);
		const Vector3 next = nextWaypoint(bird, p[3], horizontal(p[3] - p[2]), context);
		p = { p[1], p[2], p[3], next };

		if (bird.flightTime > settings.minFlightTime && getRandomFloat01() < settings.landChance)
		{
			bird.position = p[1];
			if (tryStartLanding(bird, context))
				return;
		}
	}

	const float t = bird.progress;
	bird.position = DirectX::SimpleMath::Vector3::CatmullRom(p[0], p[1], p[2], p[3], t);

	Vector3 direction = catmullRomTangent(p, t);
	direction.Normalize();
	orient(bird, direction, 0.6f, context);

	// Flap faster when climbing, glide on the way down.
	float targetSpeed = settings.mediumSpeed;
	std::string_view clip = "flight";
	if (direction.y > 0.2f)
		targetSpeed = settings.fastSpeed;
	else if (direction.y < -0.1f)
	{
		targetSpeed = settings.slowSpeed;
		clip = "flightGlide";
	}

	bird.speed += (targetSpeed - bird.speed) * std::min(1.0f, dt);

	const float climbBoost = std::clamp(direction.y * 2.0f, 0.0f, 0.65f);
	const float flightAnimScale = std::clamp(bird.speed / std::max(settings.mediumSpeed, 0.1f) + climbBoost, 0.75f, 2.0f);

	if (bird.clipTimer > 1.0f)
		setClip(bird, clip, true, context, clip == "flight" ? flightAnimScale : 1.0f);
	else if (bird.clip == "flight")
		setClip(bird, "flight", true, context, flightAnimScale);
}

bool Birds::tryStartLanding(Bird& bird, const WildlifeContext& context) const
{
	const auto& settings = context.settings.bird;
	const Vector3 forward = headingDirection(bird.yaw);
	const Vector3 spot = bird.position + headingDirection(bird.yaw + getRandomFloat(-0.8f, 0.8f)) * getRandomFloat(12, 25);

	const auto ground = context.world.findSuitableGround(spot, settings.maxSlopeDegrees);
	if (!ground || findThreat(ground->position, settings.spookDistance * 2, context))
		return false;

	const Vector3 target = ground->position;
	Vector3 inbound = horizontal(target - bird.position);
	const float distance = inbound.Length();
	inbound.Normalize();

	const Vector3 above = target - inbound * 3.0f + Vector3(0, 4, 0);
	if (!context.world.isPathClear(bird.position, above) || !context.world.isPathClear(above, target + Vector3(0, 0.5f, 0)))
		return false;

	bird.approach = { bird.position, bird.position + forward * distance * 0.35f, above, target };
	const float length = Vector3::Distance(bird.position, above) + Vector3::Distance(above, target);
	const float landingClipDuration = model
		? clipDuration(*model, context.scene.GetComponent<ECS::AnimationComponent>(bird.entity), "landing", LandingClipDuration)
		: LandingClipDuration;
	bird.state = State::Landing;
	bird.progress = 0;
	// The eased curve starts at 1.5x the average speed.
	bird.duration = std::max(length * 1.5f / settings.mediumSpeed, landingClipDuration);
	setClip(bird, "flightGlide", true, context);
	return true;
}

void Birds::updateLanding(Bird& bird, const WildlifeContext& context) const
{
	bird.progress = std::min(1.0f, bird.progress + context.deltaTime / bird.duration);
	const float u = bird.progress;
	const float eased = (u + 1 - (1 - u) * (1 - u)) * 0.5f;

	const Vector3 next = bezier(bird.approach, eased);
	const float landingClipDuration = model
		? clipDuration(*model, context.scene.GetComponent<ECS::AnimationComponent>(bird.entity), "landing", LandingClipDuration)
		: LandingClipDuration;
	const bool flaring = (1 - u) * bird.duration <= landingClipDuration;
	if (flaring)
		setClip(bird, "landing", false, context);

	orient(bird, next - bird.position, flaring ? 0.0f : 0.6f, context);
	bird.position = next;

	if (u >= 1)
	{
		bird.groundTime = getRandomFloat(context.settings.bird.minGroundTime, context.settings.bird.maxGroundTime);
		startIdle(bird, context);
	}
}

void Birds::startIdle(Bird& bird, const WildlifeContext& context) const
{
	bird.state = State::Idle;
	bird.timer = getRandomFloat(1.5f, 5.0f);
	setClip(bird, "idle", true, context);
}

void Birds::startWalking(Bird& bird, const WildlifeContext& context) const
{
	bird.state = State::Walking;
	bird.walkTarget = bird.position + headingDirection(bird.yaw + getRandomFloat(-2.0f, 2.0f)) * getRandomFloat(0.5f, 3.0f);
	bird.timer = 12.0f;
	setClip(bird, "walking", true, context);
}

void Birds::updateWalking(Bird& bird, const WildlifeContext& context) const
{
	const auto& settings = context.settings.bird;
	const float dt = context.deltaTime;
	bird.timer -= dt;
	bird.groundTime -= dt;

	const Vector3 toTarget = horizontal(bird.walkTarget - bird.position);
	if (toTarget.Length() < 0.15f || bird.timer <= 0 || bird.groundTime <= 0)
	{
		startIdle(bird, context);
		return;
	}

	orient(bird, toTarget, 0, context);

	// Turn in place before walking off backwards.
	const Vector3 forward = headingDirection(bird.yaw);
	Vector3 direction = toTarget;
	direction.Normalize();
	if (forward.Dot(direction) < 0.5f)
		return;

	const Vector3 next = bird.position + forward * settings.walkSpeed * dt;
	const auto ground = context.world.findSuitableGround(next, settings.maxSlopeDegrees);
	if (!ground)
	{
		startIdle(bird, context);
		return;
	}

	bird.position = ground->position;
}

void Birds::startTakeOff(Bird& bird, const Vector3* threat, const WildlifeContext& context) const
{
	const Vector3 away = threat ? horizontal(bird.position - *threat) : Vector3::Zero;
	float yaw = away.LengthSquared() > 0.01f
		? std::atan2(away.x, away.z) + getRandomFloat(-0.5f, 0.5f)
		: bird.yaw + getRandomFloat(-1.0f, 1.0f);

	const Vector3 start = bird.position;
	for (int attempt = 0; attempt < 5; attempt++)
	{
		const Vector3 forward = headingDirection(yaw);
		bird.approach = { start, start + Vector3(0, 1.5f, 0), start + forward * 3.0f + Vector3(0, 4, 0), start + forward * 9.0f + Vector3(0, 6, 0) };

		if (context.world.isPathClear(start + Vector3(0, 0.5f, 0), bird.approach[3]))
			break;

		yaw += 1.25f;
	}

	bird.state = State::TakeOff;
	bird.progress = 0;
	setClip(bird, "takeoff", false, context);
}

void Birds::orient(Bird& bird, Vector3 direction, float pitchScale, const WildlifeContext& context) const
{
	const float dt = context.deltaTime;
	if (dt <= 0 || direction.LengthSquared() < 1e-10f)
		return;

	direction.Normalize();
	float turn = 0;
	if (std::abs(direction.x) + std::abs(direction.z) > 0.05f)
	{
		turn = wrapAngle(std::atan2(direction.x, direction.z) - bird.yaw);
		turn *= std::min(1.0f, dt * 6.0f);
		bird.yaw = wrapAngle(bird.yaw + turn);
	}

	const float pitch = -std::asin(std::clamp(direction.y, -1.0f, 1.0f)) * pitchScale;
	const float roll = pitchScale > 0 ? std::clamp(-turn / dt * 0.6f, -0.6f, 0.6f) : 0.0f;
	const float blend = std::min(1.0f, dt * 4.0f);
	bird.pitch += (pitch - bird.pitch) * blend;
	bird.roll += (roll - bird.roll) * blend;
}

void Birds::setClip(Bird& bird, std::string_view clip, bool loop, const WildlifeContext& context, float speedScale) const
{
	auto* animation = context.scene.GetComponent<ECS::AnimationComponent>(bird.entity);
	if (!animation)
		return;

	const float speed = bird.baseAnimationSpeed * speedScale;
	const bool clipChanged = bird.clip != clip;
	if (!clipChanged && std::abs(animation->speed - speed) < 0.01f)
		return;

	bird.clip = clip;
	if (clipChanged)
		bird.clipTimer = 0;
	animation->clip = clip;
	animation->loop = loop;
	animation->speed = speed;
	context.scene.NotifyComponentChanged<ECS::AnimationComponent>(bird.entity);
}

void Birds::apply(const Bird& bird, const WildlifeContext& context) const
{
	ObjectTransformation transform;
	transform.position = bird.position;
	transform.orientation = Quaternion::CreateFromYawPitchRoll(bird.yaw, bird.pitch, bird.roll);
	transform.scale = Vector3(context.settings.bird.scale);
	applyTransform(bird, transform, context);
}

const Vector3* Birds::findThreat(Vector3 position, float distance, const WildlifeContext& context) const
{
	if (distance <= 0.0f)
		return nullptr;

	for (const auto& threat : context.threats)
	{
		if (Vector3::DistanceSquared(position, threat) < distance * distance)
			return &threat;
	}

	return nullptr;
}
