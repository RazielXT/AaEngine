#include "BodyPoseDriver.h"
#include <algorithm>

using namespace BodyMath;

namespace
{
	constexpr float Pi = 3.14159265f;

	float frac(float v) { return v - floorf(v); }
	float lerp(float a, float b, float t) { return a + (b - a) * t; }
	float sideOf(int limb) { return BodyRig::isLeft(limb) ? -1.f : 1.f; }
	int legIndex(int limb) { return limb == BodyRig::LegL || limb == BodyRig::ArmL ? 0 : 1; }

	float wrapAngle(float a)
	{
		a = fmodf(a + Pi, 2.f * Pi);
		if (a < 0)
			a += 2.f * Pi;
		return a - Pi;
	}

	float yawOf(Vector3 forward) { return atan2f(forward.x, forward.z); }
	float yawOf(const Quaternion& q) { return yawOf(rotate(q, Vector3::UnitZ)); }

	Vector3 horizontalOf(Vector3 v) { v.y = 0; return v; }

	constexpr int Arms[] = { BodyRig::ArmL, BodyRig::ArmR };
	constexpr int Legs[] = { BodyRig::LegL, BodyRig::LegR };
}

float BodyPoseDriver::Context::pelvisY() const
{
	return m.eyeHeight + m.eyeOffset.y - p.eyeAbovePelvis();
}

float BodyPoseDriver::Context::shoulderY() const
{
	return m.eyeHeight + m.eyeOffset.y - p.shoulderBelowEye();
}

Vector3 BodyPoseDriver::Context::toLocal(Vector3 world) const
{
	return rotate(rootInv, world - rootPos);
}

Vector3 BodyPoseDriver::Context::toLocalDir(Vector3 world) const
{
	return rotate(rootInv, world);
}

Vector3 BodyPoseDriver::Context::toWorld(Vector3 local) const
{
	return rootPos + rotate(rootRot, local);
}

void BodyPoseDriver::reset()
{
	initialized = false;
	fadeTime = 1e3f;
	lean = sideLean = 0;
	acceleration = {};
	hands = {};
	latchWeight[0] = latchWeight[1] = 0;
	turnStep = {};
	upperTwist = 0;
	standWeight = standTarget = 0;
	groundEntered = true;
}

Vector3 BodyPoseDriver::targetFacing(const PlayerBody::Motion& m) const
{
	Vector3 dir = m.viewForward;

	switch (m.state)
	{
	case State::WallRun: dir = m.wallRunDir; break;
	case State::WallClimb: dir = -m.wallNormal; break;
	case State::Mantle:
	case State::Hang: dir = m.ledge.direction; break;
	case State::Slide:
	case State::Roll: dir = m.moveDir; break;
	default: break;
	}

	dir.y = 0;
	if (dir.LengthSquared() < 1e-4f)
		dir = m.viewForward;

	return dir;
}

float BodyPoseDriver::viewDelta() const
{
	float delta = viewYaw - bodyYaw;
	while (delta > 1.5f * Pi)
		delta -= 2.f * Pi;
	while (delta < -1.5f * Pi)
		delta += 2.f * Pi;
	return delta;
}

void BodyPoseDriver::updateRootRotation(float dt, const PlayerBody::Motion& m)
{
	float speed = horizontalOf(m.velocity - m.groundVelocity).Length();
	standTarget = m.state == State::Ground ? 1.f - smooth01((speed - 0.15f) / 0.3f) : 0.f;

	float rawView = yawOf(targetFacing(m));
	viewYaw += wrapAngle(rawView - lastRawViewYaw);
	lastRawViewYaw = rawView;

	// Standing body keeps facing until turn in place steps rotate it
	if (standTarget >= 1.f && m.state == State::Ground && !groundEntered)
	{
		if (turnStep.active)
		{
			// Follow view during the steps, limited per sequence so fast spins chain multiple sequences
			float wanted = viewYaw + turnStep.viewOffset - turnStep.fromYaw;
			turnStep.targetYaw = turnStep.fromYaw + std::clamp(wanted, -settings.maxTurnStepAngle, settings.maxTurnStepAngle);
			turnStep.t += dt / turnStep.duration;

			bodyYaw = lerp(turnStep.fromYaw, turnStep.targetYaw, smooth01(turnStep.t));
			rootRotation = axisAngle(Vector3::UnitY, bodyYaw);
		}
		return;
	}

	turnStep.active = false;
	float step = wrapAngle(rawView - bodyYaw) * dampFactor(settings.turnRate, dt);
	float maxStep = settings.maxTurnSpeed * dt;
	bodyYaw += std::clamp(step, -maxStep, maxStep);
	rootRotation = axisAngle(Vector3::UnitY, bodyYaw);
}

std::array<float, 2> BodyPoseDriver::updateStandFeet(const Context& c, const std::array<Pose::Limb, 2>& rest)
{
	std::array<float, 2> lift{};

	Vector3 restWorld[2];
	Quaternion restRotation[2];
	auto updateRest = [&](const Quaternion& rootRot)
		{
			for (int k = 0; k < 2; k++)
			{
				restWorld[k] = c.rootPos + rotate(rootRot, horizontalOf(rest[k].position));
				restRotation[k] = then(rest[k].rotation, rootRot);
			}
		};

	if (!turnStep.active)
	{
		updateRest(c.rootRot);

		float delta = viewDelta();

		int farthest = 0;
		float drift[2];
		for (int k = 0; k < 2; k++)
			drift[k] = horizontalOf(standFeet[k].position - restWorld[k]).Length();
		if (drift[1] > drift[0])
			farthest = 1;

		bool turn = fabs(delta) > settings.turnInPlaceAngle;
		if (turn || drift[farthest] > settings.standStepDistance)
		{
			auto& s = turnStep;
			s.active = true;
			s.t = 0;
			s.fromYaw = bodyYaw;
			s.viewOffset = bodyYaw + delta - viewYaw;
			s.targetYaw = bodyYaw + (turn ? std::clamp(delta, -settings.maxTurnStepAngle, settings.maxTurnStepAngle) : 0.f);
			// Bigger difference means faster turning, step quicker
			s.duration = settings.turnStepTime * std::clamp(1.2f * settings.turnInPlaceAngle / std::max(fabs(delta), 1e-3f), 0.55f, 1.f);
			// Positive yaw turns right, lead with the foot on the turning side
			s.lead = turn ? (delta > 0 ? 1 : 0) : farthest;

			for (auto& f : standFeet)
			{
				f.stepFrom = f.position;
				f.stepFromRotation = f.rotation;
			}
		}
	}

	if (turnStep.active)
	{
		auto& s = turnStep;
		updateRest(axisAngle(Vector3::UnitY, s.targetYaw));

		const float stepLength = 0.6f;
		for (int k = 0; k < 2; k++)
		{
			auto& f = standFeet[k];
			float start = k == s.lead ? 0.f : 1.f - stepLength;
			float q = (s.t - start) / stepLength;

			if (q <= 0)
				continue;

			if (q < 1)
			{
				float e = smooth01(q);
				f.position = Vector3::Lerp(f.stepFrom, restWorld[k], e);
				f.rotation = Quaternion::Slerp(f.stepFromRotation, restRotation[k], e);
				lift[k] = settings.turnStepLift * sinf(Pi * q);
			}
			else
			{
				f.position = restWorld[k];
				f.rotation = restRotation[k];
			}
		}

		if (s.t >= 1.f)
			s.active = false;
	}

	return lift;
}

void BodyPoseDriver::update(float dt, const PlayerBody& body, const BodyRig& rig, BodyRig::Input& out)
{
	auto& m = body.getMotion();
	auto& proportions = rig.proportions;

	if (!initialized)
	{
		bodyYaw = viewYaw = lastRawViewYaw = yawOf(targetFacing(m));
		rootRotation = axisAngle(Vector3::UnitY, bodyYaw);
		lastVelocity = m.velocity;
		lastState = m.state;
		groundEntered = true;
		initialized = true;
	}

	updateRootRotation(dt, m);

	Quaternion rootInv;
	rootRotation.Inverse(rootInv);

	Context c{ body, m, proportions, rig, dt, m.position, rootRotation, rootInv, rotate(rootRotation, Vector3::UnitZ), rotate(rootRotation, Vector3::UnitX) };

	if (dt > 0)
	{
		acceleration = Vector3::Lerp(acceleration, (m.velocity - lastVelocity) / dt, dampFactor(8.f, dt));
		lastVelocity = m.velocity;
	}

	if (m.state != lastState)
	{
		fadeFrom = output;
		fadeTime = 0;

		if (m.state == State::WallClimb)
		{
			// Lead hand reaches first, other follows a bit later
			for (int k = 0; k < 2; k++)
			{
				auto& h = hands[k];
				h.planted = false;
				h.from = rig.get(k == 0 ? BodyRig::HandL : BodyRig::HandR).position;
				h.position = h.from;
				bool lead = (k == 1) == (m.animSide > 0);
				h.t = lead ? 0.f : -0.5f;
			}
		}
		if (m.state == State::Mantle)
		{
			// Hands are already on the ledge when climbing up from hang
			float weight = lastState == State::Hang ? 1.f : 0.f;
			latchWeight[0] = latchWeight[1] = weight;
		}
		if (m.state == State::Ground)
			groundEntered = true;

		lastState = m.state;
	}

	Pose pose;
	neutralPose(c, pose);

	switch (m.state)
	{
	case State::Ground: poseGround(c, pose); break;
	case State::Air: poseAir(c, pose); break;
	case State::WallRun: poseWallRun(c, pose); break;
	case State::WallClimb: poseWallClimb(c, pose); break;
	case State::Mantle: poseMantle(c, pose); break;
	case State::Hang: poseHang(c, pose); break;
	case State::Slide: poseSlide(c, pose); break;
	case State::Roll: poseRoll(c, pose); break;
	}

	fadeTime += dt;
	if (fadeTime < settings.transitionTime)
		pose = blend(fadeFrom, pose, smooth01(fadeTime / settings.transitionTime));

	output = pose;

	out.rootPosition = c.rootPos;
	out.rootRotation = rootRotation;
	out.pelvisOffset = pose.pelvisOffset;
	out.pelvisRotation = pose.pelvis;
	out.spineRotation = pose.spine;
	out.chestRotation = pose.chest;

	// Head matches the camera: roll around view axis, then pitch, then yaw
	float pitch = m.lookPitch + m.viewPitch;
	out.headRotation = then(then(axisAngle(Vector3::UnitZ, -m.viewRoll), axisAngle(Vector3::UnitX, -pitch)), axisAngle(Vector3::UnitY, m.lookYaw));
	out.headFollowChest = pose.headFollowChest;

	out.eyePosition = m.position + Vector3(0, m.eyeHeight, 0) + m.eyeOffset;
	if (settings.firstPerson && (m.state == State::Ground || m.state == State::Air))
	{
		Vector3 lookForward(sinf(m.lookYaw), 0, cosf(m.lookYaw));
		out.eyePosition -= lookForward * settings.lookDownPushBack * saturate(-sinf(m.lookPitch));
	}
	out.headLock = pose.headLock;

	for (int i = 0; i < BodyRig::LimbCount; i++)
	{
		auto& src = pose.limbs[i];
		auto& dst = out.limbs[i];
		// Anchored part of the target comes from the shoulder / hip instead of root position
		dst.position = c.rootPos * (1.f - src.anchorWeight) + rotate(rootRotation, src.position);
		dst.anchorWeight = src.anchorWeight;
		dst.rotation = then(src.rotation, rootRotation);
		dst.pole = rotate(rootRotation, src.pole);
		dst.rotationWeight = src.rotationWeight;
	}
}

void BodyPoseDriver::neutralPose(const Context& c, Pose& pose) const
{
	auto& p = c.p;
	auto& m = c.m;

	// Lower eyes than standing bend the torso forward, head keeps looking along camera
	float standingEye = p.pelvisHeight + p.eyeAbovePelvis();
	float crouch = saturate((standingEye - 0.05f - (m.eyeHeight + m.eyeOffset.y)) / (standingEye - settings.crouchEyeHeight));

	pose.pelvisOffset = { 0, c.pelvisY(), 0 };
	pose.pelvis = axisAngle(Vector3::UnitX, crouch * 0.4f);
	pose.spine = axisAngle(Vector3::UnitX, crouch * 0.35f);
	pose.chest = axisAngle(Vector3::UnitX, crouch * 0.2f - std::clamp(m.lookPitch, -1.f, 1.f) * 0.25f);
	pose.headLock = 1.f;
	pose.headFollowChest = 0;

	for (int leg : Legs)
	{
		float side = sideOf(leg);
		auto& foot = pose.limbs[leg];
		foot.position = { side * (p.hipWidth + 0.02f + crouch * 0.06f), 0, -crouch * 0.35f };
		foot.rotation = axisAngle(Vector3::UnitY, side * 0.12f);
		foot.pole = { side * 0.15f, 0, 1 };
		foot.rotationWeight = 1.f;
	}

	for (int arm : Arms)
	{
		float side = sideOf(arm);
		auto& hand = pose.limbs[arm];
		// Relaxed, hanging from the shoulder with a slight elbow bend
		hand.position = armOffset(p, side, 0.05f, 0.18f, 0.06f);
		hand.anchorWeight = 1.f;
		hand.rotation = Quaternion::Identity;
		hand.pole = { side * 0.3f, 0, -1 };
		hand.rotationWeight = 0;
	}
}

Vector3 BodyPoseDriver::armOffset(const BodyRig::Proportions& p, float side, float swingAngle, float elbowBend, float outward)
{
	// Arm hanging down, rotated forward around shoulder, forearm rotated further by elbow bend
	auto dir = [](float a) { return Vector3(0, -cosf(a), sinf(a)); };

	Vector3 upper = dir(swingAngle) * p.upperArm;
	Vector3 lower = dir(swingAngle + elbowBend) * p.lowerArm;
	// Slightly shorter than full length so the elbow keeps its bend
	Vector3 offset = (upper + lower) * 0.99f;
	offset.x += side * outward;
	return offset;
}

void BodyPoseDriver::snapFoot(const Context& c, Pose::Limb& foot, float lift) const
{
	Vector3 world = c.toWorld({ foot.position.x, 0, foot.position.z });
	Vector3 normal = Vector3::UnitY;
	float groundY = c.rootPos.y;

	const float above = 0.6f;
	PlayerBody::SurfaceHit hit;
	if (c.body.raycast(world + Vector3(0, above, 0), -Vector3::UnitY, above + 0.6f, hit) && hit.normal.y > 0.5f)
	{
		groundY = hit.point.y;
		normal = hit.normal;
	}

	world.y = groundY + c.p.ankleHeight + lift + foot.position.y;
	foot.position = c.toLocal(world);

	// Keep foot yaw, align sole with ground
	Vector3 forward = rotate(then(foot.rotation, c.rootRot), Vector3::UnitZ);
	forward -= normal * forward.Dot(normal);
	Quaternion worldRot = fromZY(forward, normal);
	foot.rotation = then(worldRot, c.rootInv);
}

Vector3 BodyPoseDriver::onWall(const Context& c, Vector3 local, Vector3 wallPoint, Vector3 wallNormal, float gap) const
{
	Vector3 world = c.toWorld(local);
	float distance = (world - wallPoint).Dot(wallNormal);
	world -= wallNormal * (distance - gap);
	return c.toLocal(world);
}

bool BodyPoseDriver::findWall(const Context& c, Vector3 originLocal, Vector3& point, Vector3& normal) const
{
	Vector3 origin = c.toWorld(originLocal);
	Vector3 dir = -c.m.wallNormal;
	float length = c.m.radius + 1.2f;

	PlayerBody::SurfaceHit hit;
	if (c.body.raycast(origin, dir, length, hit) && fabs(hit.normal.y) < 0.5f)
	{
		point = hit.point;
		normal = hit.normal;
		return true;
	}

	point = origin + dir * (c.m.radius + 0.05f);
	normal = c.m.wallNormal;
	return false;
}

BodyPoseDriver::Gait BodyPoseDriver::computeGait(const Context& c, Vector3 localVelocity) const
{
	auto& m = c.m;

	Gait g;
	localVelocity.y = 0;
	float speed = localVelocity.Length();
	if (speed > 0.05f)
		g.dir = localVelocity / speed;

	g.amount = smooth01((speed - 0.3f) / 0.8f);
	g.run = smooth01((speed - 3.f) / 3.f);

	// Planted foot moves back exactly with body speed, contact time shortens when stride would overstretch the leg
	float strideTime = 2.f / std::max(m.stepRate, 0.5f);
	float duty = lerp(0.62f, 0.3f, saturate((speed - 2.f) / 4.f));
	duty = std::clamp(settings.maxStanceTravel / std::max(speed * strideTime, 1e-3f), 0.12f, duty);
	float travel = speed * duty * strideTime * g.amount;
	float lift = lerp(settings.walkLift, settings.runLift, g.run) * g.amount;

	for (int k = 0; k < 2; k++)
	{
		// Camera bob is lowest at phase 3/4 PI (+ k PI), that is mid stance of the supporting foot
		float phase = m.stepPhase + k * Pi;
		float t = frac((phase - 0.75f * Pi) / (2.f * Pi) + duty * 0.5f);

		if (t < duty)
		{
			g.along[k] = travel * (0.5f - t / duty);
			g.armSwing[k] = cosf(Pi * t / duty);
		}
		else
		{
			float q = (t - duty) / (1.f - duty);
			g.along[k] = travel * (-0.5f + smooth01(q));
			g.lift[k] = lift * sinf(Pi * powf(q, 0.7f));
			g.armSwing[k] = -cosf(Pi * q);
		}

		g.swing[k] = travel > 0.05f ? g.along[k] / (travel * 0.5f) : 0.f;
		g.armSwing[k] *= g.amount;
	}

	return g;
}

void BodyPoseDriver::poseGround(const Context& c, Pose& pose)
{
	auto& m = c.m;
	auto& p = c.p;

	std::array<Pose::Limb, 2> rest = { pose.limbs[BodyRig::LegL], pose.limbs[BodyRig::LegR] };

	Gait g = computeGait(c, c.toLocalDir(m.velocity - m.groundVelocity));

	for (int leg : Legs)
	{
		int k = legIndex(leg);
		auto& foot = pose.limbs[leg];
		foot.position += g.dir * g.along[k];
		snapFoot(c, foot, g.lift[k]);
	}

	// Standing feet stay planted in world, gait feet take over when moving
	if (groundEntered)
	{
		standWeight = standTarget;
		turnStep.active = false;
		groundEntered = false;

		for (int leg : Legs)
		{
			auto& f = standFeet[legIndex(leg)];
			f.position = c.toWorld(pose.limbs[leg].position);
			f.rotation = then(pose.limbs[leg].rotation, c.rootRot);
		}
	}
	standWeight = lerp(standWeight, standTarget, dampFactor(10.f, c.dt));

	if (standWeight < 0.02f)
	{
		for (int leg : Legs)
		{
			auto& f = standFeet[legIndex(leg)];
			f.position = c.toWorld(pose.limbs[leg].position);
			f.rotation = then(pose.limbs[leg].rotation, c.rootRot);
		}
	}
	else
	{
		std::array<float, 2> lift{};
		// Feet carried by moving ground, and slide along with slow body drift (e.g. creeping down a slope)
		// so they are never left behind the center of mass
		Vector3 drift = horizontalOf(m.velocity - m.groundVelocity);
		for (auto& f : standFeet)
			f.position += (m.groundVelocity + drift) * c.dt;

		if (standTarget >= 1.f)
			lift = updateStandFeet(c, rest);

		for (int leg : Legs)
		{
			int k = legIndex(leg);
			auto& f = standFeet[k];

			Pose::Limb planted = pose.limbs[leg];
			planted.position = c.toLocal(f.position);
			planted.position.y = 0;
			planted.rotation = then(f.rotation, c.rootInv);
			snapFoot(c, planted, lift[k]);

			auto& foot = pose.limbs[leg];
			foot.position = Vector3::Lerp(foot.position, planted.position, standWeight);
			foot.rotation = Quaternion::Slerp(foot.rotation, planted.rotation, standWeight);
		}
	}

	// Upper body turns towards view when body lags behind (turning in place)
	float targetTwist = std::clamp(viewDelta(), -settings.maxUpperBodyTwist, settings.maxUpperBodyTwist);
	upperTwist = lerp(upperTwist, targetTwist, dampFactor(20.f, c.dt));
	float twist = upperTwist;
	Quaternion handsTwist = axisAngle(Vector3::UnitY, twist * 0.7f);

	// Arms swing around shoulders opposite to legs, elbows bend more when running and on forward swing
	for (int arm : Arms)
	{
		float side = sideOf(arm);
		float swing = -g.armSwing[legIndex(arm)];
		auto& hand = pose.limbs[arm];

		float amplitude = lerp(settings.walkArmSwing, settings.runArmSwing, g.run);
		float bend = lerp(settings.walkElbowBend, settings.runElbowBend, g.run) + std::max(0.f, swing) * lerp(0.2f, 0.35f, g.run);
		// Running hands come slightly across the body on forward swing
		float outward = lerp(0.06f, 0.08f, g.run) - std::max(0.f, swing) * 0.07f * g.run;
		Vector3 offset = armOffset(p, side, lerp(0.f, -0.15f, g.run) + swing * amplitude, lerp(0.18f, bend, g.amount), outward);

		hand.position = rotate(handsTwist, offset);
		hand.pole = rotate(handsTwist, hand.pole);
	}

	// Lean forward with pace and acceleration, into turns
	Vector3 accel = c.toLocalDir(acceleration);
	float targetLean = g.run * 0.15f + std::clamp(accel.z * 0.015f, -0.1f, 0.15f);
	float targetSide = std::clamp(accel.x * 0.025f, -0.3f, 0.3f) * g.amount;
	lean = lerp(lean, targetLean, dampFactor(6.f, c.dt));
	sideLean = lerp(sideLean, targetSide, dampFactor(6.f, c.dt));

	// Hips twist with stride, shoulders counter rotate
	float stride = g.armSwing[0] * 0.12f;
	pose.pelvis = then(pose.pelvis, axisAngle(Vector3::UnitY, stride));
	pose.spine = then(then(then(axisAngle(Vector3::UnitX, lean), axisAngle(Vector3::UnitZ, -sideLean)), pose.spine), axisAngle(Vector3::UnitY, twist * 0.35f));
	pose.chest = then(pose.chest, axisAngle(Vector3::UnitY, -stride * 1.8f + twist * 0.35f));
}

void BodyPoseDriver::poseAir(const Context& c, Pose& pose)
{
	auto& m = c.m;
	auto& p = c.p;

	float rise = saturate(m.velocity.y / 4.f);
	float fall = saturate(-m.velocity.y / 5.f);
	float pelvisY = c.pelvisY();

	// Ground below to reach for before landing
	float groundDistance = 100.f;
	PlayerBody::SurfaceHit hit;
	if (m.velocity.y < 0 && c.body.raycast(c.rootPos + Vector3(0, 0.3f, 0), -Vector3::UnitY, 2.3f, hit))
		groundDistance = hit.distance - 0.3f;

	// Jumping forward reaches with the lead foot to land on it first
	float forward = saturate(c.toLocalDir(m.velocity).z / 5.f);

	for (int leg : Legs)
	{
		float side = sideOf(leg);
		bool lead = (side > 0) == (m.animSide > 0);
		auto& foot = pose.limbs[leg];

		float reachForward = settings.jumpLeadReach * forward;
		Vector3 jump = lead ? Vector3(side * p.hipWidth, pelvisY - 0.5f - 0.15f * forward, 0.28f + reachForward) : Vector3(side * p.hipWidth, pelvisY - 0.78f, -0.18f - 0.1f * forward);
		Vector3 drop = lead ? Vector3(side * (p.hipWidth + 0.03f), pelvisY - 0.8f, 0.08f + reachForward * 0.8f) : Vector3(side * (p.hipWidth + 0.03f), pelvisY - 0.72f, 0.08f - 0.2f * forward);
		foot.position = Vector3::Lerp(jump, drop, fall);

		float reach = saturate(1.f - groundDistance / 0.8f) * fall;
		foot.position.y = lerp(foot.position.y, -groundDistance + p.ankleHeight, reach);
		foot.position.y = std::max(foot.position.y, -groundDistance + p.ankleHeight);

		foot.rotation = then(axisAngle(Vector3::UnitX, 0.35f * (1.f - reach) * (lead ? 1.f - forward : 1.f)), foot.rotation);
		foot.pole = { side * 0.1f, 0, 1 };
	}

	for (int arm : Arms)
	{
		float side = sideOf(arm);
		Vector3 up = armOffset(p, side, 0.9f, 0.9f, 0.04f);
		Vector3 balance = armOffset(p, side, 0.3f, 0.5f, 0.25f);
		pose.limbs[arm].position = Vector3::Lerp(Vector3::Lerp(pose.limbs[arm].position, up, rise), balance, fall);
	}

	lean = lerp(lean, 0.05f + 0.1f * rise, dampFactor(4.f, c.dt));
	sideLean = lerp(sideLean, 0.f, dampFactor(4.f, c.dt));
	pose.spine = then(axisAngle(Vector3::UnitX, lean), pose.spine);
}

void BodyPoseDriver::poseWallRun(const Context& c, Pose& pose)
{
	auto& m = c.m;
	auto& p = c.p;

	float side = c.right.Dot(-m.wallNormal) > 0 ? 1.f : -1.f;	// wall on right = 1
	float pelvisY = c.pelvisY();

	Vector3 wallPoint, wallNormal;
	findWall(c, { 0, pelvisY, 0 }, wallPoint, wallNormal);

	// Bank away from wall, feet run on it
	pose.pelvis = then(pose.pelvis, axisAngle(Vector3::UnitZ, side * 0.3f));
	pose.spine = then(axisAngle(Vector3::UnitX, 0.12f), pose.spine);

	Vector3 velocity = m.velocity;
	velocity.y = 0;
	Gait g = computeGait(c, c.toLocalDir(velocity));

	Quaternion footOnWall = then(fromZY(m.wallRunDir, wallNormal + Vector3::UnitY), c.rootInv);

	for (int leg : Legs)
	{
		int k = legIndex(leg);
		auto& foot = pose.limbs[leg];
		Vector3 local(sideOf(leg) * p.hipWidth, pelvisY - 0.78f + g.lift[k] * 0.4f, g.along[k]);
		foot.position = onWall(c, local, wallPoint, wallNormal, 0.06f + g.lift[k] * 0.5f);
		foot.rotation = footOnWall;
		foot.pole = { 0, 0.3f, 1 };
	}

	for (int arm : Arms)
	{
		float armSide = sideOf(arm);
		float swing = -g.armSwing[legIndex(arm)];
		auto& hand = pose.limbs[arm];

		if (armSide == side)
		{
			// Brushing the wall
			Vector3 local(armSide * 0.45f, c.shoulderY() - 0.1f, 0.2f + swing * 0.15f);
			hand.position = onWall(c, local, wallPoint, wallNormal, 0.04f);
			hand.anchorWeight = 0;
			hand.rotation = then(fromYZ(Vector3::UnitY + c.forward, wallNormal), c.rootInv);
			hand.rotationWeight = 1.f;
		}
		else
			hand.position = armOffset(p, armSide, 0.35f - swing * 0.3f, 0.7f, 0.3f);	// balancing away from wall
	}
}

void BodyPoseDriver::poseWallClimb(const Context& c, Pose& pose)
{
	auto& m = c.m;
	auto& p = c.p;

	Vector3 wallPoint, wallNormal;
	findWall(c, { 0, c.shoulderY(), 0 }, wallPoint, wallNormal);

	auto toWall = [&](Vector3 world, float gap)
		{
			return world - wallNormal * ((world - wallPoint).Dot(wallNormal) - gap);
		};

	Quaternion palmOnWall = then(fromYZ(Vector3::UnitY, wallNormal), c.rootInv);

	// Hands latch onto wall and stay until body climbs past them, then reach higher
	for (int k = 0; k < 2; k++)
	{
		int arm = Arms[k];
		float side = sideOf(arm);
		auto& h = hands[k];
		auto& other = hands[1 - k];

		Vector3 shoulder = c.toWorld({ side * p.shoulderWidth, c.shoulderY(), 0 });
		Vector3 reach = toWall(shoulder + Vector3(0, 0.42f, 0) + c.right * side * 0.05f, 0.03f);

		if (h.planted)
		{
			bool passed = h.position.y < shoulder.y - 0.1f;
			bool overstretched = (h.position - shoulder).Length() > p.armLength() * 1.08f;
			if ((passed || overstretched) && other.planted)
			{
				h.planted = false;
				h.t = 0;
				h.from = h.position;
			}
		}
		else
		{
			h.t += c.dt / settings.handSwingTime;
			if (h.t >= 1.f)
			{
				h.planted = true;
				h.position = reach;
			}
			else if (h.t > 0)
				h.position = Vector3::Lerp(h.from, reach, smooth01(h.t)) + wallNormal * 0.1f * sinf(Pi * h.t);
		}

		auto& hand = pose.limbs[arm];
		hand.position = c.toLocal(h.position);
		hand.anchorWeight = 0;
		hand.rotation = palmOnWall;
		hand.rotationWeight = h.planted ? 1.f : saturate(h.t);
		hand.pole = { side * 0.6f, -1.f, -0.2f };
	}

	// Feet push against wall in alternating steps
	for (int leg : Legs)
	{
		float offset = leg == BodyRig::LegL ? 0.f : Pi;
		Vector3 local(sideOf(leg) * p.hipWidth, c.pelvisY() - 0.62f + 0.12f * sinf(m.climbPhase + offset), 0);
		auto& foot = pose.limbs[leg];
		foot.position = onWall(c, local, wallPoint, wallNormal, 0.12f);
		foot.rotation = axisAngle(Vector3::UnitX, -0.3f);
		foot.pole = { 0, -0.2f, 1 };
	}
}

void BodyPoseDriver::poseMantle(const Context& c, Pose& pose)
{
	auto& m = c.m;
	auto& p = c.p;

	Vector3 dir = m.ledge.direction;
	Vector3 right = Vector3::UnitY.Cross(dir);
	Quaternion palmDown = then(fromYZ(dir, Vector3::UnitY), c.rootInv);

	for (int k = 0; k < 2; k++)
	{
		int arm = Arms[k];
		float side = sideOf(arm);
		bool used = !m.ledge.vault || (side > 0) == (m.animSide > 0);

		Vector3 shoulder = c.toWorld({ side * p.shoulderWidth, c.shoulderY(), 0 });
		Vector3 target = m.ledge.top + right * side * (m.ledge.vault ? 0.1f : 0.22f) - dir * 0.05f + Vector3(0, 0.03f, 0);
		bool reachable = (target - shoulder).Length() < p.armLength() * 1.15f;

		latchWeight[k] = lerp(latchWeight[k], used && reachable ? 1.f : 0.f, dampFactor(14.f, c.dt));

		auto& hand = pose.limbs[arm];
		// Free hand is shoulder relative, latched is absolute, both blend linearly with anchor weight
		Vector3 free = armOffset(p, side, 0.8f, 0.6f, 0.12f);
		hand.position = Vector3::Lerp(free, c.toLocal(target), latchWeight[k]);
		hand.anchorWeight = 1.f - latchWeight[k];
		hand.rotation = palmDown;
		hand.rotationWeight = latchWeight[k];
	}

	float pelvisY = c.pelvisY();
	for (int leg : Legs)
	{
		float side = sideOf(leg);
		auto& foot = pose.limbs[leg];
		if (m.ledge.vault)
			foot.position = { side * p.hipWidth - m.animSide * 0.25f, pelvisY - 0.45f, 0.1f };
		else
			foot.position = { side * p.hipWidth, pelvisY - 0.55f, 0.15f };
		foot.pole = { side * 0.2f, 0, 1 };
	}

	pose.spine = then(axisAngle(Vector3::UnitX, 0.25f), pose.spine);
}

void BodyPoseDriver::poseHang(const Context& c, Pose& pose)
{
	auto& m = c.m;
	auto& p = c.p;

	// Hands over the edge, body hanging straight below with legs loosely against the wall
	Vector3 dir = m.ledge.direction;
	Vector3 right = Vector3::UnitY.Cross(dir);
	Vector3 edge = m.ledge.top - dir * 0.2f;
	Quaternion palmDown = then(fromYZ(dir, Vector3::UnitY), c.rootInv);

	for (int arm : Arms)
	{
		float side = sideOf(arm);
		auto& hand = pose.limbs[arm];
		hand.position = c.toLocal(edge + dir * 0.03f + right * side * 0.22f + Vector3(0, 0.02f, 0));
		hand.anchorWeight = 0;
		hand.rotation = palmDown;
		hand.rotationWeight = 1.f;
		hand.pole = { side * 0.8f, -0.6f, -0.3f };
	}

	float pelvisY = c.pelvisY();
	for (int leg : Legs)
	{
		float side = sideOf(leg);
		float sway = 0.03f * sinf(m.stateTime * 2.f + side);
		auto& foot = pose.limbs[leg];
		foot.position = { side * p.hipWidth, pelvisY - 0.85f, 0.1f + sway };
		foot.rotation = then(axisAngle(Vector3::UnitX, 0.3f), foot.rotation);
		foot.pole = { side * 0.1f, 0, 1 };
	}

	pose.spine = then(axisAngle(Vector3::UnitX, 0.08f), pose.spine);
}

void BodyPoseDriver::poseSlide(const Context& c, Pose& pose)
{
	auto& m = c.m;
	auto& p = c.p;

	// Sitting low, leaning back, lead leg stretched forward
	pose.pelvis = axisAngle(Vector3::UnitX, -0.35f);
	pose.spine = Quaternion::Identity;
	pose.chest = axisAngle(Vector3::UnitX, 0.2f - std::clamp(m.lookPitch, -1.f, 1.f) * 0.25f);

	for (int leg : Legs)
	{
		float side = sideOf(leg);
		bool lead = (side > 0) == (m.animSide > 0);
		auto& foot = pose.limbs[leg];
		foot.rotation = Quaternion::Identity;

		if (lead)
		{
			foot.position = { side * p.hipWidth, 0, 0.75f };
			foot.pole = { 0, 1, 0.3f };
		}
		else
		{
			foot.position = { side * p.hipWidth * 1.6f, 0, 0.0f };
			foot.pole = { side, 0.3f, 0.6f };
		}
		snapFoot(c, foot, 0);

		if (lead)
			foot.rotation = then(axisAngle(Vector3::UnitX, -0.5f), foot.rotation);
	}

	// Hands down at the sides for balance
	for (int arm : Arms)
		pose.limbs[arm].position = armOffset(p, sideOf(arm), -0.2f, 0.4f, 0.2f);
}

void BodyPoseDriver::poseRoll(const Context& c, Pose& pose)
{
	auto& m = c.m;

	// Tucked ball spinning forward in sync with camera
	Quaternion spin = axisAngle(Vector3::UnitX, 2.f * Pi * m.rollProgress);
	Vector3 center(0, 0.45f, 0);
	auto ball = [&](Vector3 v) { return center + rotate(spin, v); };

	pose.headLock = 0;
	pose.headFollowChest = 1.f;
	pose.pelvisOffset = ball({ 0, -0.15f, -0.1f });
	pose.pelvis = then(axisAngle(Vector3::UnitX, 0.6f), spin);
	pose.spine = axisAngle(Vector3::UnitX, 0.5f);
	pose.chest = axisAngle(Vector3::UnitX, 0.4f);

	for (int leg : Legs)
	{
		float side = sideOf(leg);
		auto& foot = pose.limbs[leg];
		foot.position = ball({ side * 0.12f, -0.3f, 0.25f });
		foot.rotation = spin;
		foot.pole = rotate(spin, { 0, 1, 1 });
	}

	for (int arm : Arms)
	{
		float side = sideOf(arm);
		auto& hand = pose.limbs[arm];
		hand.position = ball({ side * 0.2f, -0.05f, 0.35f });
		hand.anchorWeight = 0;
		hand.pole = rotate(spin, { side, -0.5f, -0.5f });
	}
}

BodyPoseDriver::Pose BodyPoseDriver::blend(const Pose& a, const Pose& b, float w)
{
	Pose r;
	r.pelvisOffset = Vector3::Lerp(a.pelvisOffset, b.pelvisOffset, w);
	r.pelvis = Quaternion::Slerp(a.pelvis, b.pelvis, w);
	r.spine = Quaternion::Slerp(a.spine, b.spine, w);
	r.chest = Quaternion::Slerp(a.chest, b.chest, w);
	r.headLock = lerp(a.headLock, b.headLock, w);
	r.headFollowChest = lerp(a.headFollowChest, b.headFollowChest, w);

	for (int i = 0; i < BodyRig::LimbCount; i++)
	{
		auto& la = a.limbs[i];
		auto& lb = b.limbs[i];
		auto& lr = r.limbs[i];
		lr.position = Vector3::Lerp(la.position, lb.position, w);
		lr.rotation = Quaternion::Slerp(la.rotation, lb.rotation, w);
		lr.pole = Vector3::Lerp(la.pole, lb.pole, w);
		lr.rotationWeight = lerp(la.rotationWeight, lb.rotationWeight, w);
		lr.anchorWeight = lerp(la.anchorWeight, lb.anchorWeight, w);
	}

	return r;
}
