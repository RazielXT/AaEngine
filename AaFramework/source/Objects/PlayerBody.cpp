#include "PlayerBody.h"
#include "Physics/PhysicsManager.h"
#include "FirstPersonCamera.h"
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <algorithm>

using namespace JPH;
#include "JoltPhysics/Samples/Layers.h"

namespace
{
	// Surfaces usable for parkour (ledges, walls), ignores light dynamic objects
	class ParkourBodyFilter : public BodyFilter
	{
	public:

		ParkourBodyFilter(BodyID ignore, float minDynamicMass) : ignore(ignore), maxInvMass(1.f / minDynamicMass) {}

		bool ShouldCollide(const BodyID& id) const override
		{
			return id != ignore;
		}

		bool ShouldCollideLocked(const Body& body) const override
		{
			if (body.IsSensor())
				return false;
			if (body.IsDynamic())
				return body.GetMotionProperties()->GetInverseMass() <= maxInvMass;

			return true;
		}

	private:

		BodyID ignore;
		float maxInvMass;
	};

	Vec3 moveTowards(Vec3 current, Vec3 target, float maxDelta)
	{
		Vec3 diff = target - current;
		float len = diff.Length();
		if (len <= maxDelta || len < 1e-6f)
			return target;

		return current + diff * (maxDelta / len);
	}

	// Rotate horizontal direction towards target direction by max angle
	Vec3 rotateTowards(Vec3 from, Vec3 to, float maxAngle)
	{
		float angle = atan2f(from.Cross(to).GetY(), from.Dot(to));
		angle = std::clamp(angle, -maxAngle, maxAngle);
		return Quat::sRotation(Vec3::sAxisY(), angle) * from;
	}

	float smoothstep(float x)
	{
		x = std::clamp(x, 0.f, 1.f);
		return x * x * (3.f - 2.f * x);
	}

	float wrapAngle(float a)
	{
		while (a > JPH_PI) a -= 2 * JPH_PI;
		while (a < -JPH_PI) a += 2 * JPH_PI;
		return a;
	}

	Vector3 toVector3(Vec3 v)
	{
		return { v.GetX(), v.GetY(), v.GetZ() };
	}
}

PlayerBody::PlayerBody(PhysicsManager& p) : physics(p)
{
}

PlayerBody::~PlayerBody()
{
}

void PlayerBody::initialize(Vector3 position)
{
	auto& t = tuning;

	// Shapes have origin at feet
	auto makeShape = [&](float height) -> RefConst<Shape>
		{
			float halfCylinder = std::max(0.01f, 0.5f * height - t.radius);
			return RotatedTranslatedShapeSettings(Vec3(0, 0.5f * height, 0), Quat::sIdentity(), new CapsuleShape(halfCylinder, t.radius)).Create().Get();
		};
	standingShape = makeShape(t.standingHeight);
	crouchingShape = makeShape(t.crouchHeight);

	CharacterVirtualSettings settings;
	settings.mShape = standingShape;
	settings.mMaxSlopeAngle = DegreesToRadians(t.maxSlopeAngle);
	settings.mMaxStrength = t.maxPushForce;
	settings.mMass = t.mass;
	settings.mPenetrationRecoverySpeed = 1.0f;
	settings.mPredictiveContactDistance = 0.1f;
	settings.mBackFaceMode = EBackFaceMode::CollideWithBackFaces;
	settings.mSupportingVolume = JPH::Plane(Vec3::sAxisY(), -t.radius); // only lower hemisphere can stand on ground
	settings.mEnhancedInternalEdgeRemoval = true;

	character = new CharacterVirtual(&settings, RVec3(position.x, position.y, position.z), Quat::sIdentity(), 0, physics.system);

	state = State::Air;
	stateTime = 0;
	velocity = Vec3::sZero();
	eyeHeight = t.standingEyeHeight;
	crouched = false;

	cachedPosition = position;
}

const char* PlayerBody::getStateName() const
{
	switch (state)
	{
	case State::Ground: return crouched ? "Crouch" : "Ground";
	case State::Air: return "Air";
	case State::Slide: return "Slide";
	case State::WallRun: return "WallRun";
	case State::WallClimb: return "WallClimb";
	case State::Mantle: return ledge.canVault ? "Vault" : "Mantle";
	case State::Hang: return "Hang";
	case State::Roll: return "Roll";
	}
	return "";
}

Vec3 PlayerBody::feet() const
{
	return Vec3(character->GetPosition());
}

Vec3 PlayerBody::gravity() const
{
	return physics.system->GetGravity() * tuning.gravityScale;
}

float PlayerBody::targetRunSpeed() const
{
	return tuning.runSpeed + (tuning.maxRunSpeed - tuning.runSpeed) * momentum;
}

float PlayerBody::speedToMomentum(float speed) const
{
	return std::clamp((speed - tuning.runSpeed) / (tuning.maxRunSpeed - tuning.runSpeed), 0.f, 1.f);
}

Vec3 PlayerBody::alongGround(Vec3 h) const
{
	Vec3 n = character->GetGroundNormal();
	if (n.GetY() < 0.5f)
		return h;

	float len = h.Length();
	Vec3 onPlane = h + Vec3(0, -h.Dot(n) / n.GetY(), 0);
	return onPlane.NormalizedOr(Vec3::sZero()) * len;
}

Vec3 PlayerBody::groundRelativeVelocity() const
{
	Vec3 n = character->GetGroundNormal();
	Vec3 rel = velocity - character->GetGroundVelocity();
	if (n.GetY() < 0.5f)
		return horizontal(rel);

	Vec3 tangential = rel - n * rel.Dot(n);
	return horizontal(tangential).NormalizedOr(Vec3::sZero()) * tangential.Length();
}

void PlayerBody::setState(State s)
{
	state = s;
	stateTime = 0;
}

void PlayerBody::update(float deltaTime, FirstPersonCamera& view)
{
	if (!character)
		return;

	float dt = std::min(deltaTime, 1.f / 20.f);
	if (dt <= 0)
		return;

	auto& t = tuning;

	// Movement basis from camera yaw
	Vector3 f = view.getForwardDirection();
	viewForward = Vec3(f.x, 0, f.z).NormalizedOr(Vec3::sAxisZ());
	viewRight = Vec3::sAxisY().Cross(viewForward);

	forwardInput = float(input.forward) - float(input.back);
	float sideInput = float(input.right) - float(input.left);
	wishDir = (viewForward * forwardInput + viewRight * sideInput).NormalizedOr(Vec3::sZero());

	input.upBuffer = std::max(0.f, input.upBuffer - dt);
	input.sinceDownPress += dt;
	stunTimer = std::max(0.f, stunTimer - dt);
	lastWallTimer = std::max(0.f, lastWallTimer - dt);
	coyoteTimer = std::max(0.f, coyoteTimer - dt);
	ledgeCooldown = std::max(0.f, ledgeCooldown - dt);
	stateTime += dt;

	// Lost ground support since last update (walked off edge, steep slope)
	bool grounded = character->GetGroundState() == CharacterVirtual::EGroundState::OnGround;
	if (!grounded && (state == State::Ground || state == State::Slide || state == State::Roll))
	{
		coyoteTimer = t.coyoteTime;
		airTime = 0;
		setState(State::Air);
	}

	Vec3 desired;
	int transitions = 0;
	State before;
	do
	{
		before = state;
		switch (state)
		{
		case State::Ground: desired = updateGround(dt); break;
		case State::Air: desired = updateAir(dt); break;
		case State::Slide: desired = updateSlide(dt); break;
		case State::WallRun: desired = updateWallRun(dt); break;
		case State::WallClimb: desired = updateWallClimb(dt); break;
		case State::Mantle: desired = updateMantle(dt); break;
		case State::Hang: desired = updateHang(dt); break;
		case State::Roll: desired = updateRoll(dt); break;
		}
	}
	// state functions returning zero vector after a transition request re-evaluation in the new state
	while (before != state && desired.IsNearZero() && ++transitions < 3);

	CharacterVirtual::ExtendedUpdateSettings updateSettings;
	bool groundMode = state == State::Ground || state == State::Slide || state == State::Roll;
	if (!groundMode)
	{
		updateSettings.mStickToFloorStepDown = Vec3::sZero();
		updateSettings.mWalkStairsStepUp = Vec3::sZero();
	}
	else if (state != State::Ground)
		updateSettings.mWalkStairsStepUp = Vec3(0, 0.25f, 0);

	auto bpFilter = physics.system->GetDefaultBroadPhaseLayerFilter(Layers::MOVING);
	auto objFilter = physics.system->GetDefaultLayerFilter(Layers::MOVING);

	Vec3 oldPos = feet();

	character->SetLinearVelocity(desired);
	character->ExtendedUpdate(dt, gravity(), updateSettings, bpFilter, objFilter, {}, {}, physics.getTempAllocator());

	// Velocity is what was really achieved (blocked by walls, ceilings, slopes)
	{
		Vec3 actual = (feet() - oldPos) / dt;
		Vec3 actualH = horizontal(actual);
		float desiredHLen = horizontal(desired).Length();
		float actualHLen = actualH.Length();
		if (actualHLen > desiredHLen && actualHLen > 1e-5f)
			actualH *= desiredHLen / actualHLen;

		float vy = desired.GetY();
		if (vy > 0 && actual.GetY() < vy * 0.5f)
			vy = std::max(actual.GetY(), 0.f);
		else if (vy < 0 && actual.GetY() > vy)
			vy = std::min(actual.GetY(), 0.f);

		velocity = actualH + Vec3(0, vy, 0);
	}

	grounded = character->GetGroundState() == CharacterVirtual::EGroundState::OnGround;
	if (grounded && (state == State::Air || state == State::WallRun || state == State::WallClimb) && desired.GetY() <= 0.1f)
		onLanded(-desired.GetY());

	Vec3 h = horizontal(velocity);
	if (h.LengthSq() > 0.01f)
		lastHorizontalDir = h.Normalized();

	cachedPosition = toVector3(feet());
	cachedDirection = toVector3(viewForward);
	cachedVelocity = toVector3(velocity);

	updateView(dt, view);
	updateMotion(view);

	// Hanging allows looking around to either side, but not across the back
	if (state == State::Hang)
		view.setYawLimit(atan2f(ledge.direction.GetX(), ledge.direction.GetZ()), DegreesToRadians(t.hangLookLimit));
	else
		view.clearYawLimit();
}

Vec3 PlayerBody::updateGround(float dt)
{
	auto& t = tuning;

	airTime = 0;

	Vec3 groundVel = character->GetGroundVelocity();
	Vec3 h = groundRelativeVelocity();
	float speed = h.Length();

	if (input.upBuffer > 0 && stunTimer <= 0)
	{
		if (tryUpAction(true))
			return reevaluate();

		return jump(velocity);
	}

	if (input.down && speed >= t.slideMinSpeed && stunTimer <= 0)
	{
		setCrouched(true);
		moveDir = h / speed;
		moveSpeed = speed;
		setState(State::Slide);
		return reevaluate();
	}

	if (crouched != input.down)
		setCrouched(input.down); // standing up fails when there is no room

	// Momentum builds with continuous forward running, it is lost when blocked or turning sharply
	bool runningForward = forwardInput > 0 && !crouched && stunTimer <= 0 && wishDir.Dot(viewForward) > 0.7f;
	if (runningForward)
		momentum += dt / t.momentumBuildTime;
	else
		momentum -= t.momentumDecay * dt;

	momentum = std::min(momentum, speedToMomentum(speed + 1.0f));

	if (speed > 1.0f)
	{
		float turn = acosf(std::clamp((h / speed).Dot(lastHorizontalDir), -1.f, 1.f));
		float turnRate = turn / dt;
		if (turnRate > 3.0f)
			momentum -= (turnRate - 3.0f) * dt * 0.4f;
	}
	momentum = std::clamp(momentum, 0.f, 1.f);

	float targetSpeed;
	if (crouched)
		targetSpeed = t.crouchSpeed;
	else
	{
		float forwardness = std::max(0.f, wishDir.Dot(viewForward));
		targetSpeed = t.walkSpeed + (targetRunSpeed() - t.walkSpeed) * forwardness;
	}

	if (stunTimer > 0)
		targetSpeed *= 0.35f;

	// Uphill slower, downhill slightly faster
	Vec3 slopeDown = horizontal(character->GetGroundNormal());
	if (!wishDir.IsNearZero() && slopeDown.Length() > 1e-3f)
	{
		float uphill = -wishDir.Dot(slopeDown);
		targetSpeed *= uphill > 0 ? (1.f - 0.6f * uphill) : (1.f - 0.3f * uphill);
	}

	Vec3 desiredH = wishDir * targetSpeed;
	float accel = t.groundAcceleration;

	if (wishDir.IsNearZero())
		accel = t.groundDeceleration;
	else if (speed > targetSpeed && h.Dot(wishDir) > 0)
	{
		// Keep extra speed from jumps/slides/kicks and bleed it slowly
		desiredH = wishDir * std::max(targetSpeed, speed - t.overSpeedDeceleration * dt);
	}

	h = moveTowards(h, desiredH, accel * dt);

	return groundVel + alongGround(h) + gravity() * dt;
}

Vec3 PlayerBody::jump(Vec3 vel)
{
	auto& t = tuning;

	setCrouched(false);
	input.upBuffer = 0;
	coyoteTimer = 0;
	airTime = 0;
	setState(State::Air);

	return horizontal(vel) + Vec3(0, t.jumpSpeed, 0);
}

Vec3 PlayerBody::updateAir(float dt)
{
	auto& t = tuning;

	airTime += dt;

	if (crouched && !input.down)
		setCrouched(false);

	if (input.upBuffer > 0)
	{
		if (coyoteTimer > 0)
			return jump(velocity);

		if (tryUpAction(false))
			return reevaluate();
	}
	else
	{
		// Grab ledges automatically when moving towards them
		if (forwardInput > 0 && tryLedge(viewForward, t.mantleMaxHeightAir, true, true))
			return reevaluate();

		// Jump towards a wall turns into wall climb
		if (input.up && airTime < 0.3f && tryWallClimb())
			return reevaluate();

		// Holding up action keeps chaining wall runs
		if (input.up && airTime > 0.1f && tryWallRun())
			return reevaluate();
	}

	Vec3 h = horizontal(velocity);
	float speed = h.Length();

	// Air control can steer, but not gain speed over current pace
	if (!wishDir.IsNearZero())
	{
		Vec3 newH = h + wishDir * t.airAcceleration * dt;
		float maxSpeed = std::max(speed, t.walkSpeed);
		float newSpeed = newH.Length();
		if (newSpeed > maxSpeed)
			newH *= maxSpeed / newSpeed;
		h = newH;
	}

	float vy = velocity.GetY() + gravity().GetY() * dt;

	return h + Vec3(0, vy, 0);
}

bool PlayerBody::tryUpAction(bool fromGround)
{
	auto& t = tuning;

	if (tryLedge(viewForward, fromGround ? t.mantleMaxHeightGround : t.mantleMaxHeightAir, true, !fromGround))
		return true;

	if (tryWallClimb())
		return true;

	if (tryWallRun())
		return true;

	return false;
}

bool PlayerBody::tryLedge(Vec3 direction, float maxHeight, bool allowVault, bool allowHang)
{
	auto& t = tuning;

	if (ledgeCooldown > 0)
		return false;

	Ledge l;
	float speed = horizontal(velocity).Length();
	float reach = t.radius + 0.55f + std::max(0.f, horizontal(velocity).Dot(direction)) * t.ledgeLookAhead;
	if (!findLedge(direction, t.mantleMinHeight, maxHeight, reach, l))
		return false;

	float height = l.top.GetY() - feet().GetY();

	l.canVault = allowVault && l.canVault && !l.needsCrouch && speed >= t.vaultMinSpeed && height <= t.vaultMaxHeight;

	// High ledge grabbed from air hangs first, unless there is no free space below the ledge
	bool hang = allowHang && !l.canVault && height >= t.hangMinHeight;
	if (hang)
	{
		Vec3 wallFace = l.top - l.direction * 0.2f;
		Vec3 hangFeet = wallFace - l.direction * (t.radius + 0.02f);
		hangFeet.SetY(l.top.GetY() - t.hangDepth);

		RayHit ground;
		hang = shapeFits(standingShape, hangFeet) && !castRay(hangFeet + Vec3(0, 0.1f, 0), -Vec3::sAxisY(), 0.4f, ground) && setCrouched(false);
		if (hang)
			hangPosition = hangFeet;
	}

	if (l.needsCrouch && !hang)
		setCrouched(true);

	ledge = l;
	input.upBuffer = 0;
	animSide = -animSide;

	if (hang)
	{
		setState(State::Hang);
		return true;
	}

	mantleRising = true;
	mantleStartY = feet().GetY();
	mantleSpeed = ledge.canVault ? std::max(speed, t.runSpeed) : t.mantleForwardSpeed;
	mantleApproachSpeed = std::max(0.5f, horizontal(velocity).Dot(ledge.direction));
	setState(State::Mantle);

	return true;
}

Vec3 PlayerBody::updateHang(float dt)
{
	auto& t = tuning;

	airTime = 0;

	if (stateTime > 0.15f)
	{
		// Down action pressed while hanging drops from the ledge
		if (input.down && input.sinceDownPress < stateTime)
		{
			ledgeCooldown = t.hangReleaseCooldown;
			lastWallNormal = ledge.wallNormal;
			lastWallTimer = 1.0f;
			setState(State::Air);
			return ledge.wallNormal * 0.5f;
		}

		if (input.upBuffer > 0)
		{
			input.upBuffer = 0;

			// Looking at the ledge climbs up, looking away jumps off the wall towards look direction
			if (viewForward.Dot(ledge.direction) >= 0)
			{
				if (ledge.needsCrouch)
					setCrouched(true);

				mantleRising = true;
				mantleStartY = feet().GetY();
				mantleSpeed = t.mantleForwardSpeed;
				mantleApproachSpeed = 0.5f;
				setState(State::Mantle);
				return reevaluate();
			}

			ledgeCooldown = t.hangReleaseCooldown;
			lastWallNormal = ledge.wallNormal;
			lastWallTimer = 1.0f;
			setState(State::Air);
			return viewForward * t.wallKickSpeed + Vec3(0, t.wallKickUpSpeed, 0);
		}
	}

	// Pull into hang position and stay there
	Vec3 diff = hangPosition - feet();
	float distance = diff.Length();
	if (distance < 1e-3f)
		return Vec3::sZero();

	return diff * (std::min(distance / dt, t.hangSnapSpeed) / distance);
}

Vec3 PlayerBody::updateMantle(float dt)
{
	auto& t = tuning;

	Vec3 f = feet();

	if (stateTime > 1.2f)
	{
		// Got stuck
		ledgeCooldown = 0.5f;
		setState(State::Air);
		return reevaluate();
	}

	if (mantleRising)
	{
		float targetY = ledge.top.GetY() + (ledge.canVault ? 0.15f : 0.05f);
		float dy = targetY - f.GetY();

		if (dy > 0)
		{
			float rise = ledge.canVault ? std::max(t.mantleRiseSpeed * 1.6f, dy / 0.15f) : t.mantleRiseSpeed;
			float forward = ledge.canVault ? mantleSpeed * 0.5f : mantleApproachSpeed;
			return Vec3(0, rise, 0) + ledge.direction * forward;
		}

		mantleRising = false;
	}

	// Move over the edge until the body is above the top surface
	float remaining = horizontal(ledge.top - f).Dot(ledge.direction) + t.radius;
	if (remaining <= 0)
	{
		if (ledge.canVault)
		{
			if (forwardInput > 0)
				momentum = std::max(momentum, speedToMomentum(mantleSpeed));

			setState(State::Air);
			return ledge.direction * mantleSpeed + Vec3(0, 1.0f, 0);
		}

		setState(character->GetGroundState() == CharacterVirtual::EGroundState::OnGround ? State::Ground : State::Air);
		return ledge.direction * t.mantleForwardSpeed + gravity() * dt;
	}

	return ledge.direction * mantleSpeed + Vec3(0, -0.5f, 0);
}

bool PlayerBody::tryWallRun()
{
	auto& t = tuning;

	Vec3 h = horizontal(velocity);
	float speed = h.Length();
	if (speed < t.wallRunMinSpeed)
		return false;

	Vec3 dir = h / speed;
	Vec3 side = Vec3::sAxisY().Cross(dir);
	Vec3 origin = feet() + Vec3(0, 1.0f, 0);
	float length = t.radius + t.wallRunDetectDistance;

	RayHit best;
	best.distance = FLT_MAX;
	for (Vec3 probe : { side, -side, (dir + side).Normalized(), (dir - side).Normalized() })
	{
		RayHit hit;
		if (findWall(origin, probe, length, hit) && hit.distance < best.distance)
			best = hit;
	}
	if (best.distance == FLT_MAX)
		return false;

	Vec3 n = best.normal;

	// Head on is a wall climb
	if (dir.Dot(-n) > 0.8f)
		return false;

	// Can't run on the same wall again right after leaving it
	if (lastWallTimer > 0 && n.Dot(lastWallNormal) > 0.9f)
		return false;

	Vec3 along = h - n * h.Dot(n);
	float alongSpeed = along.Length();
	if (alongSpeed < t.wallRunMinSpeed * 0.75f)
		return false;

	wallNormal = n;
	wallRunDir = along / alongSpeed;
	wallRunSpeed = std::max(speed, t.wallRunMinSpeed);

	float vy = velocity.GetY();
	vy = vy > -2.0f ? std::max(vy, t.wallRunUpSpeed) : t.wallRunUpSpeed * 0.5f;
	velocity = wallRunDir * wallRunSpeed + Vec3(0, vy, 0);

	input.upBuffer = 0;
	setState(State::WallRun);

	return true;
}

Vec3 PlayerBody::updateWallRun(float dt)
{
	auto& t = tuning;

	airTime += dt;

	auto leaveWall = [&]()
		{
			// very short contact doesn't count as used wall
			if (stateTime > 0.1f)
			{
				lastWallNormal = wallNormal;
				lastWallTimer = 1.0f;
			}
			setState(State::Air);
		};

	Vec3 origin = feet() + Vec3(0, 1.0f, 0);
	float probeLength = t.radius + t.wallRunDetectDistance + 0.2f;
	RayHit hit;
	bool onWall = findWall(origin, -wallNormal, probeLength, hit) && hit.normal.Dot(wallNormal) > 0.7f;
	if (!onWall)
		onWall = findWall(origin, (wallRunDir - wallNormal).Normalized(), probeLength * 1.4f, hit) && hit.normal.Dot(wallNormal) > 0.7f;

	if (!onWall)
	{
		// Wall ended, continue in air with current velocity
		leaveWall();
		return wallRunDir * wallRunSpeed + Vec3(0, velocity.GetY(), 0);
	}

	// Follow wall curvature
	wallNormal = hit.normal;
	wallRunDir = (wallRunDir - wallNormal * wallRunDir.Dot(wallNormal)).NormalizedOr(wallRunDir);

	float gravityScale = stateTime > t.wallRunMaxTime * 0.66f ? t.wallRunLateGravityScale : t.wallRunGravityScale;
	// wall friction limits falling speed
	float vy = std::max(velocity.GetY() + gravity().GetY() * gravityScale * dt, -t.wallRunMaxFallSpeed);

	if (input.upBuffer > 0 && stateTime > 0.1f)
	{
		// Wall kick, towards look direction when looking away from the wall
		input.upBuffer = 0;
		Vec3 kick;
		if (viewForward.Dot(wallNormal) > 0.25f)
			kick = viewForward * std::max(wallRunSpeed, t.runSpeed) + wallNormal * 1.5f;
		else
			kick = wallRunDir * wallRunSpeed * 0.9f + wallNormal * t.wallKickSpeed;

		leaveWall();
		return kick + Vec3(0, t.wallKickUpSpeed, 0);
	}

	if (stateTime > t.wallRunMaxTime || input.down || forwardInput < 0)
	{
		leaveWall();
		return wallRunDir * wallRunSpeed + wallNormal * 1.0f + Vec3(0, std::min(vy, 0.f), 0);
	}

	wallRunSpeed = std::max(t.wallRunMinSpeed, wallRunSpeed - 0.5f * dt);

	return wallRunDir * wallRunSpeed - wallNormal * 1.5f + Vec3(0, vy, 0);
}

bool PlayerBody::tryWallClimb()
{
	auto& t = tuning;

	if (!wallClimbAvailable || forwardInput <= 0)
		return false;

	RayHit hit;
	float reach = t.radius + 0.6f + std::max(0.f, horizontal(velocity).Dot(viewForward)) * t.ledgeLookAhead;
	if (!findWall(feet() + Vec3(0, 1.0f, 0), viewForward, reach, hit))
		return false;

	if (viewForward.Dot(-hit.normal) < 0.8f)
		return false;

	wallNormal = hit.normal;
	wallClimbApproachSpeed = std::max(1.0f, horizontal(velocity).Dot(-wallNormal));
	wallClimbAvailable = false;
	input.upBuffer = 0;
	setCrouched(false);
	setState(State::WallClimb);

	return true;
}

Vec3 PlayerBody::updateWallClimb(float dt)
{
	auto& t = tuning;

	airTime += dt;

	if (tryLedge(-wallNormal, t.mantleMaxHeightAir, false, true))
		return reevaluate();

	RayHit hit;
	bool onWall = findWall(feet() + Vec3(0, 1.0f, 0), -wallNormal, t.radius + 0.8f + wallClimbApproachSpeed * t.ledgeLookAhead, hit);
	if (onWall)
		wallNormal = hit.normal;

	if (input.upBuffer > 0 && stateTime > 0.12f)
	{
		// Kick off and turn around
		input.upBuffer = 0;

		float currentYaw = atan2f(viewForward.GetX(), viewForward.GetZ());
		float targetYaw = atan2f(wallNormal.GetX(), wallNormal.GetZ());
		pendingTurn = wrapAngle(targetYaw - currentYaw);

		lastWallNormal = wallNormal;
		lastWallTimer = 1.0f;
		setState(State::Air);

		return wallNormal * t.wallKickSpeed + Vec3(0, t.wallKickUpSpeed, 0);
	}

	float vy;
	if (stateTime < t.wallClimbTime)
		vy = t.wallClimbSpeed * (1.f - 0.7f * stateTime / t.wallClimbTime);
	else
		vy = velocity.GetY() + gravity().GetY() * dt;

	if (!onWall || input.down || stateTime > t.wallClimbTime + t.wallClimbHangTime)
	{
		lastWallNormal = wallNormal;
		lastWallTimer = 1.0f;
		setState(State::Air);
		return wallNormal * 0.5f + Vec3(0, vy, 0);
	}

	return -wallNormal * wallClimbApproachSpeed + Vec3(0, vy, 0);
}

Vec3 PlayerBody::updateSlide(float dt)
{
	auto& t = tuning;

	// Slide jump keeps momentum
	if (input.upBuffer > 0 && setCrouched(false))
		return jump(moveDir * moveSpeed);

	// Speed lost against obstacles
	moveSpeed = std::min(moveSpeed, groundRelativeVelocity().Length() + 1.0f);

	// Gravity along the slope accelerates downhill
	Vec3 n = character->GetGroundNormal();
	Vec3 g = gravity();
	Vec3 slopeAccel = horizontal(g - n * g.Dot(n));

	Vec3 h = moveDir * moveSpeed + slopeAccel * dt;
	float speed = std::max(0.f, h.Length() - t.slideFriction * dt);

	if (h.LengthSq() > 1e-6f)
		moveDir = h.Normalized();
	if (!wishDir.IsNearZero() && wishDir.Dot(moveDir) > -0.5f)
		moveDir = rotateTowards(moveDir, wishDir, t.slideSteering * dt);

	moveSpeed = std::min(speed, t.maxRunSpeed * 1.5f);
	momentum = std::max(momentum, speedToMomentum(moveSpeed));

	if (moveSpeed < t.slideEndSpeed || (!input.down && stateTime > 0.35f))
	{
		momentum = std::min(momentum, speedToMomentum(moveSpeed + 1.0f));
		setState(State::Ground);
		return reevaluate();
	}

	return character->GetGroundVelocity() + alongGround(moveDir * moveSpeed) + g * dt;
}

Vec3 PlayerBody::updateRoll(float dt)
{
	auto& t = tuning;

	if (stateTime >= t.rollDuration)
	{
		if (input.down && moveSpeed >= t.slideMinSpeed)
		{
			setState(State::Slide);
			return reevaluate();
		}

		setCrouched(false);
		if (forwardInput > 0)
			momentum = std::max(momentum, speedToMomentum(moveSpeed));

		setState(State::Ground);
		return reevaluate();
	}

	if (!wishDir.IsNearZero() && wishDir.Dot(moveDir) > 0)
		moveDir = rotateTowards(moveDir, wishDir, 1.0f * dt);

	return character->GetGroundVelocity() + alongGround(moveDir * moveSpeed) + gravity() * dt;
}

void PlayerBody::onLanded(float impactSpeed)
{
	auto& t = tuning;

	wallClimbAvailable = true;
	lastWallTimer = 0;
	airTime = 0;

	Vec3 h = horizontal(velocity);
	float speed = h.Length();
	velocity = h;

	landingDipVelocity -= std::min(impactSpeed, 20.f) * 0.06f;

	if (impactSpeed > t.safeLandingSpeed)
	{
		if (input.sinceDownPress < t.rollWindow)
		{
			// Timed roll keeps the pace
			moveDir = speed > 0.5f ? h / speed : viewForward;
			moveSpeed = std::max(speed, t.runSpeed * 0.8f);
			setCrouched(true);
			setState(State::Roll);
			return;
		}

		// Hard landing, stumble and lose all momentum
		stunTimer = t.hardLandingStun * std::clamp(impactSpeed / t.safeLandingSpeed, 1.f, 2.f);
		momentum = 0;
		velocity = h * 0.2f;
		landingDipVelocity -= 1.0f;
		startLandingAnim(1.f + std::clamp((impactSpeed - t.safeLandingSpeed) / t.safeLandingSpeed, 0.f, 1.f));
		setState(State::Ground);
		return;
	}

	// Light to medium landing staggers a bit and costs some speed
	float severity = std::clamp((impactSpeed - t.lightLandingSpeed) / (t.safeLandingSpeed - t.lightLandingSpeed), 0.f, 1.f);
	if (impactSpeed > t.lightLandingSpeed * 0.5f)
		startLandingAnim(severity);

	if (severity > 0 && !input.down)
	{
		float keep = 1.f - t.mediumLandingSpeedLoss * severity * severity;
		h *= keep;
		speed *= keep;
		velocity = h;
		momentum = std::min(momentum, speedToMomentum(speed));
	}

	if (input.down && speed >= t.slideMinSpeed)
	{
		setCrouched(true);
		moveDir = h / speed;
		moveSpeed = speed;
		setState(State::Slide);
		return;
	}

	if (forwardInput > 0)
		momentum = std::max(momentum, speedToMomentum(speed));

	setState(State::Ground);
}

bool PlayerBody::setCrouched(bool crouch)
{
	if (crouch == crouched)
		return true;

	const Shape* shape = crouch ? crouchingShape.GetPtr() : standingShape.GetPtr();
	float maxPenetration = crouch ? FLT_MAX : 1.5f * physics.system->GetPhysicsSettings().mPenetrationSlop;

	if (!character->SetShape(shape, maxPenetration,
		physics.system->GetDefaultBroadPhaseLayerFilter(Layers::MOVING),
		physics.system->GetDefaultLayerFilter(Layers::MOVING),
		{}, {}, physics.getTempAllocator()))
		return false;

	crouched = crouch;
	return true;
}

bool PlayerBody::castRay(Vec3 origin, Vec3 direction, float length, RayHit& out) const
{
	RRayCast ray(RVec3(origin), direction * length);
	RayCastResult result;
	ParkourBodyFilter filter(character->GetInnerBodyID(), tuning.heavyObjectMass);

	if (!physics.system->GetNarrowPhaseQuery().CastRay(ray, result,
		physics.system->GetDefaultBroadPhaseLayerFilter(Layers::MOVING),
		physics.system->GetDefaultLayerFilter(Layers::MOVING),
		filter))
		return false;

	out.distance = result.mFraction * length;
	out.point = origin + direction * out.distance;

	BodyLockRead lock(physics.system->GetBodyLockInterface(), result.mBodyID);
	if (!lock.Succeeded())
		return false;

	out.normal = lock.GetBody().GetWorldSpaceSurfaceNormal(result.mSubShapeID2, RVec3(out.point));
	return true;
}

bool PlayerBody::findWall(Vec3 origin, Vec3 direction, float length, RayHit& out) const
{
	if (!castRay(origin, direction, length, out))
		return false;

	// Walls only, no floors/ceilings
	if (fabs(out.normal.GetY()) > 0.35f)
		return false;

	out.normal = horizontal(out.normal).Normalized();
	return true;
}

bool PlayerBody::shapeFits(const Shape* shape, Vec3 feetPosition) const
{
	CollideShapeSettings settings;
	settings.mActiveEdgeMode = EActiveEdgeMode::CollideOnlyWithActive;
	settings.mBackFaceMode = EBackFaceMode::CollideWithBackFaces;

	AnyHitCollisionCollector<CollideShapeCollector> collector;
	ParkourBodyFilter filter(character->GetInnerBodyID(), tuning.heavyObjectMass);

	RMat44 transform = RMat44::sTranslation(RVec3(feetPosition + shape->GetCenterOfMass()));
	physics.system->GetNarrowPhaseQuery().CollideShape(shape, Vec3::sOne(), transform, settings, RVec3::sZero(), collector,
		physics.system->GetDefaultBroadPhaseLayerFilter(Layers::MOVING),
		physics.system->GetDefaultLayerFilter(Layers::MOVING),
		filter);

	return !collector.HadHit();
}

bool PlayerBody::findLedge(Vec3 direction, float minHeight, float maxHeight, float reach, Ledge& out) const
{
	auto& t = tuning;

	Vec3 f = feet();

	// Find wall in front, lowest first
	RayHit wall;
	bool found = false;
	for (float h = minHeight + 0.05f; h <= maxHeight; h += 0.25f)
	{
		if (findWall(f + Vec3(0, h, 0), direction, reach, wall))
		{
			found = true;
			break;
		}
	}
	if (!found || direction.Dot(-wall.normal) < 0.5f)
		return false;

	Vec3 moveDir = -wall.normal;

	// Find top surface
	float probeHeight = maxHeight + 0.5f;
	Vec3 probe = wall.point + moveDir * 0.2f;
	probe.SetY(f.GetY() + probeHeight);

	RayHit top;
	if (!castRay(probe, -Vec3::sAxisY(), probeHeight - minHeight + 0.05f, top))
		return false;
	if (top.distance < 0.02f || top.normal.GetY() < 0.7f)
		return false;

	float topHeight = top.point.GetY() - f.GetY();
	if (topHeight < minHeight || topHeight > maxHeight)
		return false;

	// Free space above the edge for the body to pass over
	RayHit block;
	Vec3 over(f.GetX(), top.point.GetY() + 0.3f, f.GetZ());
	if (castRay(over, moveDir, horizontal(top.point - f).Length() + t.radius + 0.1f, block))
		return false;

	// Room for the character on top
	Vec3 stand = top.point + moveDir * (t.radius + 0.05f) + Vec3(0, 0.05f, 0);
	out.needsCrouch = false;
	if (!shapeFits(standingShape, stand))
	{
		if (!shapeFits(crouchingShape, stand))
			return false;
		out.needsCrouch = true;
	}

	// Thin obstacle with lower ground behind can be vaulted over
	Vec3 behind = wall.point + moveDir * t.vaultMaxDepth;
	behind.SetY(top.point.GetY() + 0.3f);
	RayHit beyondHit;
	out.canVault = !castRay(behind, -Vec3::sAxisY(), 0.8f, beyondHit) || beyondHit.point.GetY() < top.point.GetY() - 0.4f;

	out.top = top.point;
	out.wallNormal = wall.normal;
	out.direction = moveDir;

	return true;
}

void PlayerBody::startLandingAnim(float intensity)
{
	animSide = -animSide;

	auto& a = landingAnim;
	a.time = 0;

	if (intensity <= 1.f)
	{
		a.duration = 0.25f + 0.3f * intensity;
		a.pitch = -DegreesToRadians(2.f + 9.f * intensity);
		a.roll = animSide * DegreesToRadians(4.f * intensity);
		a.drop = 0.05f + 0.15f * intensity;
		a.sway = 0.04f * intensity;
		a.shake = 0;
	}
	else
	{
		float k = intensity - 1.f;
		a.duration = stunTimer + 0.4f;
		a.pitch = -DegreesToRadians(32.f + 18.f * k);
		a.roll = animSide * DegreesToRadians(12.f + 8.f * k);
		a.drop = 0.55f + 0.15f * k;
		a.sway = 0.18f;
		a.shake = DegreesToRadians(2.5f);
	}
}

void PlayerBody::updateView(float dt, FirstPersonCamera& view)
{
	auto& t = tuning;
	auto blend = [dt](float& value, float target, float rate) { value += (target - value) * std::min(1.f, dt * rate); };

	float targetEye = (crouched || state == State::Roll) ? t.crouchEyeHeight : t.standingEyeHeight;
	blend(eyeHeight, targetEye, 12.f);

	Vec3 h = horizontal(velocity);
	float speed = h.Length();

	Vec3 offset = Vec3::sZero();
	float pitch = 0;
	float roll = 0;

	// Footsteps, one step per PI of phase: vertical bob once per step, side sway once per stride
	{
		float target = 0;
		if (state == State::Ground && speed > 0.5f && stunTimer <= 0)
		{
			float rise = std::clamp((speed - 0.5f) / (t.headBobPeakSpeed - 0.5f), 0.f, 1.f);
			float fade = std::clamp((speed - t.headBobPeakSpeed) / (t.maxRunSpeed - t.headBobPeakSpeed), 0.f, 1.f);
			float intensity = smoothstep(rise) * (1.f - (1.f - t.sprintHeadBob) * smoothstep(fade));
			target = std::max(intensity, 0.05f) * (crouched ? 0.6f : 1.f);
		}
		else if (state == State::WallRun)
			target = 0.35f;
		blend(headBobAmount, target, 6.f);

		// Cadence saturates at high speed, longer strides instead of faster steps
		float rateRange = std::max(0.01f, t.stepRateMax - t.stepRateBase);
		motion.stepRate = t.stepRateMax - rateRange * expf(-speed * t.stepRatePerSpeed / rateRange);
		if (target > 0)
			headBobPhase += dt * JPH_PI * motion.stepRate;

		offset += Vec3(0, sinf(headBobPhase * 2.f) * t.headBobVertical * headBobAmount, 0);
		offset += viewRight * cosf(headBobPhase) * t.headBobSide * headBobAmount;
	}

	// Hand over hand wall climb
	{
		float target = state == State::WallClimb ? std::clamp(velocity.GetY() / t.wallClimbSpeed, 0.f, 1.f) : 0.f;
		blend(climbAmount, target, 8.f);

		if (state == State::WallClimb)
			climbPhase += dt * JPH_PI * t.climbStepRate * (0.4f + 0.6f * target);

		offset += Vec3(0, sinf(climbPhase * 2.f) * 0.05f * climbAmount, 0);
		offset += viewRight * sinf(climbPhase) * 0.03f * climbAmount;
		roll += sinf(climbPhase) * DegreesToRadians(3.f) * climbAmount;
	}

	// Landing dip spring
	landingDipVelocity += (-landingDip * 120.f - landingDipVelocity * 14.f) * dt;
	landingDip = std::clamp(landingDip + landingDipVelocity * dt, -0.6f, 0.2f);
	offset += Vec3(0, landingDip, 0);

	// Landing stagger / stumble
	if (landingAnim.time < landingAnim.duration)
	{
		auto& a = landingAnim;
		a.time += dt;

		float attack = std::min(0.12f, a.duration * 0.3f);
		float e = a.time < attack ? smoothstep(a.time / attack) : 1.f - smoothstep((a.time - attack) / (a.duration - attack));

		pitch += a.pitch * e;
		offset += Vec3(0, -a.drop * e, 0) + viewRight * (a.sway * e * (a.roll >= 0 ? 1.f : -1.f));

		if (a.shake > 0)
		{
			// tumble, roll swings to other side while recovering
			roll += a.roll * e * cosf(a.time * 6.f);
			pitch += a.shake * e * sinf(a.time * 31.f);
			roll += a.shake * e * sinf(a.time * 23.f + 1.f);
		}
		else
			roll += a.roll * e;
	}

	// Smoothed per state pose
	float targetPitch = 0;
	float targetRoll = 0;
	if (state == State::WallRun)
	{
		float side = viewRight.Dot(-wallNormal);
		targetRoll = -side * DegreesToRadians(12.f);
	}
	else if (state == State::WallClimb)
	{
		targetPitch = DegreesToRadians(10.f) * climbAmount;
	}
	else if (state == State::Mantle)
	{
		float height = std::max(0.1f, ledge.top.GetY() - mantleStartY);
		float p = mantleRising ? std::clamp((feet().GetY() - mantleStartY) / height, 0.f, 1.f) : 1.f;
		float arc = sinf(p * JPH_PI);

		if (ledge.canVault)
		{
			// lean on one hand
			targetPitch = -DegreesToRadians(10.f) * arc;
			targetRoll = animSide * DegreesToRadians(7.f);
		}
		else
		{
			// pull up with nod over the edge, then look down at the top while climbing over
			targetPitch = mantleRising ? -DegreesToRadians(15.f) * arc : -DegreesToRadians(8.f);
			targetRoll = animSide * DegreesToRadians(4.f) * arc;
			offset += ledge.direction * 0.1f * arc;
		}
	}
	blend(viewPitch, targetPitch, 10.f);
	blend(viewRoll, targetRoll, 8.f);
	pitch += viewPitch;
	roll += viewRoll;

	if (state == State::Roll)
		pitch += -2.f * JPH_PI * smoothstep(stateTime / t.rollDuration);

	if (pendingTurn != 0)
	{
		view.turn(pendingTurn, 0.3f);
		pendingTurn = 0;
	}

	FirstPersonCamera::ViewEffects effects;
	effects.eyeHeight = eyeHeight;
	effects.offset = toVector3(offset);
	effects.pitch = pitch;
	effects.roll = roll;
	// Critically damped spring, no sudden fov jumps when speed changes abruptly (landing, kicks, walls)
	{
		float target = std::clamp((speed - t.runSpeed) / (t.maxRunSpeed - t.runSpeed), 0.f, 1.f) * 8.f;
		float omega = 2.f / std::max(t.fovSmoothTime, 1e-3f);
		float x = omega * dt;
		float decay = 1.f / (1.f + x + 0.48f * x * x + 0.235f * x * x * x);
		float change = fovBoost - target;
		float temp = (fovBoostVelocity + omega * change) * dt;
		fovBoostVelocity = (fovBoostVelocity - omega * temp) * decay;
		fovBoost = target + (change + temp) * decay;
	}
	effects.fovOffset = fovBoost;

	view.setViewEffects(effects);

	motion.eyeHeight = effects.eyeHeight;
	motion.eyeOffset = effects.offset;
	motion.viewPitch = effects.pitch;
	motion.viewRoll = effects.roll;
}

void PlayerBody::updateMotion(const FirstPersonCamera& view)
{
	auto& m = motion;
	m.state = state;
	m.stateTime = stateTime;
	m.grounded = character->GetGroundState() == CharacterVirtual::EGroundState::OnGround;
	m.crouched = crouched;
	m.stunned = stunTimer > 0;

	m.position = cachedPosition;
	m.velocity = cachedVelocity;
	m.groundVelocity = toVector3(character->GetGroundVelocity());
	m.groundNormal = m.grounded ? toVector3(character->GetGroundNormal()) : Vector3::UnitY;
	m.viewForward = cachedDirection;
	m.lookYaw = view.getYaw();
	m.lookPitch = view.getPitch();

	m.stepPhase = headBobPhase;
	m.stepAmount = headBobAmount;
	m.climbPhase = climbPhase;
	m.climbAmount = climbAmount;
	m.animSide = animSide;

	m.wallNormal = toVector3(wallNormal);
	m.wallRunDir = toVector3(wallRunDir);
	m.moveDir = toVector3(moveDir);
	m.rollProgress = state == State::Roll ? smoothstep(stateTime / tuning.rollDuration) : 0.f;

	m.ledge.top = toVector3(ledge.top);
	m.ledge.direction = toVector3(ledge.direction);
	m.ledge.vault = ledge.canVault;
	m.ledge.rising = mantleRising;
	m.ledge.startY = mantleStartY;

	m.height = crouched ? tuning.crouchHeight : tuning.standingHeight;
	m.radius = tuning.radius;
}

bool PlayerBody::raycast(Vector3 origin, Vector3 direction, float length, SurfaceHit& out) const
{
	if (!character)
		return false;

	RayHit hit;
	if (!castRay(Vec3(origin.x, origin.y, origin.z), Vec3(direction.x, direction.y, direction.z), length, hit))
		return false;

	out.point = toVector3(hit.point);
	out.normal = toVector3(hit.normal);
	out.distance = hit.distance;
	return true;
}

bool PlayerBody::keyPressed(int key)
{
	switch (key)
	{
	case 'W': input.forward = true; break;
	case 'S': input.back = true; break;
	case 'A': input.left = true; break;
	case 'D': input.right = true; break;
	case VK_SPACE:
		if (!input.up)
			input.upBuffer = tuning.jumpBufferTime;
		input.up = true;
		break;
	case VK_SHIFT:
	case VK_CONTROL:
	case 'C':
		if (!input.down)
			input.sinceDownPress = 0;
		input.down = true;
		break;
	default: return false;
	}
	return true;
}

bool PlayerBody::keyReleased(int key)
{
	switch (key)
	{
	case 'W': input.forward = false; break;
	case 'S': input.back = false; break;
	case 'A': input.left = false; break;
	case 'D': input.right = false; break;
	case VK_SPACE: input.up = false; break;
	case VK_SHIFT:
	case VK_CONTROL:
	case 'C': input.down = false; break;
	default: return false;
	}
	return true;
}

Vector3 PlayerBody::getPosition() const
{
	return cachedPosition;
}

Vector3 PlayerBody::getDirection() const
{
	return cachedDirection;
}

Vector3 PlayerBody::getVelocity() const
{
	return cachedVelocity;
}
