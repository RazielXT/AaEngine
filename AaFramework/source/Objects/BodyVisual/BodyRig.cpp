#include "BodyRig.h"
#include <algorithm>

namespace BodyMath
{
	Quaternion fromBasis(Vector3 x, Vector3 y, Vector3 z)
	{
		Matrix m(x, y, z);
		Quaternion q = Quaternion::CreateFromRotationMatrix(m);
		q.Normalize();
		return q;
	}

	static Vector3 anyPerpendicular(Vector3 v)
	{
		Vector3 other = fabs(v.y) < 0.9f ? Vector3::UnitY : Vector3::UnitX;
		Vector3 p = other - v * v.Dot(other);
		p.Normalize();
		return p;
	}

	Quaternion fromYZ(Vector3 y, Vector3 zHint)
	{
		if (y.LengthSquared() < 1e-10f)
			y = Vector3::UnitY;
		y.Normalize();

		Vector3 z = zHint - y * y.Dot(zHint);
		if (z.LengthSquared() < 1e-8f)
			z = anyPerpendicular(y);
		z.Normalize();

		return fromBasis(y.Cross(z), y, z);
	}

	Quaternion fromZY(Vector3 z, Vector3 yHint)
	{
		if (z.LengthSquared() < 1e-10f)
			z = Vector3::UnitZ;
		z.Normalize();

		Vector3 y = yHint - z * z.Dot(yHint);
		if (y.LengthSquared() < 1e-8f)
			y = anyPerpendicular(z);
		y.Normalize();

		return fromBasis(y.Cross(z), y, z);
	}

	Quaternion axisAngle(Vector3 axis, float angle)
	{
		axis.Normalize();
		return Quaternion::CreateFromAxisAngle(axis, angle);
	}

	Quaternion yawRotation(Vector3 forward)
	{
		forward.y = 0;
		if (forward.LengthSquared() < 1e-8f)
			forward = Vector3::UnitZ;

		return fromZY(forward, Vector3::UnitY);
	}
}

using namespace BodyMath;

void BodyRig::solve(const Input& in)
{
	auto& p = proportions;

	bones[Root] = { in.rootPosition, in.rootRotation };

	Quaternion pelvisRot = then(in.pelvisRotation, in.rootRotation);
	Vector3 pelvisPos = in.rootPosition + rotate(in.rootRotation, in.pelvisOffset);

	Quaternion spineRot = then(in.spineRotation, pelvisRot);
	Vector3 spinePos = pelvisPos + rotate(pelvisRot, { 0, p.spineLength, 0 });

	Quaternion chestRot = then(in.chestRotation, spineRot);
	Vector3 chestPos = spinePos + rotate(spineRot, { 0, p.chestLength, 0 });

	Quaternion headRot = Quaternion::Slerp(in.headRotation, chestRot, saturate(in.headFollowChest));
	Quaternion neckRot = Quaternion::Slerp(chestRot, headRot, 0.5f);
	Vector3 neckPos = chestPos + rotate(chestRot, { 0, p.neckBase, 0 });
	Vector3 headPos = neckPos + rotate(neckRot, { 0, p.neckLength, 0 });

	if (in.headLock > 0)
	{
		// Lock neck below eyes in yaw-only head frame, so looking up/down pivots head without lifting the body
		Vector3 headForward = rotate(headRot, Vector3::UnitZ);
		headForward.y = 0;
		Quaternion headYaw = headForward.LengthSquared() > 1e-4f ? yawRotation(headForward) : in.rootRotation;
		Vector3 neckTarget = in.eyePosition - rotate(headYaw, { 0, p.neckLength + p.eyeOffset.y, p.eyeOffset.z });

		Vector3 delta = (neckTarget - neckPos) * saturate(in.headLock);
		pelvisPos += delta;
		spinePos += delta;
		chestPos += delta;
		neckPos += delta;
		headPos += delta;
	}

	bones[Pelvis] = { pelvisPos, pelvisRot };
	bones[Spine] = { spinePos, spineRot };
	bones[Chest] = { chestPos, chestRot };
	bones[Neck] = { neckPos, neckRot };
	bones[Head] = { headPos, headRot };

	for (float side : { -1.f, 1.f })
	{
		bool left = side < 0;

		bones[left ? ClavicleL : ClavicleR] = { chestPos + rotate(chestRot, { side * 0.03f, p.shoulderHeight - 0.02f, 0 }), chestRot };
		bones[left ? UpperArmL : UpperArmR].position = chestPos + rotate(chestRot, { side * p.shoulderWidth, p.shoulderHeight, 0 });
		bones[left ? ThighL : ThighR].position = pelvisPos + rotate(pelvisRot, { side * p.hipWidth, -p.hipDrop, 0 });
	}

	solveLimb(UpperArmL, LowerArmL, HandL, p.upperArm, p.lowerArm, in.limbs[ArmL]);
	solveLimb(UpperArmR, LowerArmR, HandR, p.upperArm, p.lowerArm, in.limbs[ArmR]);
	solveLimb(ThighL, CalfL, FootL, p.thigh, p.calf, in.limbs[LegL]);
	solveLimb(ThighR, CalfR, FootR, p.thigh, p.calf, in.limbs[LegR]);
}

void BodyRig::solveLimb(Bone anchor, Bone joint, Bone end, float upper, float lower, const Effector& effector)
{
	Vector3 a = bones[anchor].position;
	Vector3 toTarget = effector.position + a * effector.anchorWeight - a;
	float distance = toTarget.Length();
	Vector3 dir = distance > 1e-5f ? toTarget / distance : -Vector3::UnitY;

	// Soft IK eases into full extension so the joint doesn't pop straight
	float chain = upper + lower;
	float soft = ikSoftness * chain;
	float hard = chain - soft;
	if (soft > 0 && distance > hard)
		distance = hard + soft * (1.f - expf(-(distance - hard) / soft));
	distance = std::clamp(distance, fabs(upper - lower) + 1e-3f, chain);

	float cosA = std::clamp((upper * upper + distance * distance - lower * lower) / (2.f * upper * distance), -1.f, 1.f);
	float sinA = sqrtf(std::max(0.f, 1.f - cosA * cosA));

	Vector3 bend = effector.pole - dir * dir.Dot(effector.pole);
	if (bend.LengthSquared() < 1e-8f)
		bend = rotate(fromYZ(dir, Vector3::UnitZ), Vector3::UnitZ);
	bend.Normalize();

	Vector3 j = a + dir * (upper * cosA) + bend * (upper * sinA);
	Vector3 e = a + dir * distance;

	bones[anchor].rotation = fromYZ(j - a, bend);
	bones[joint] = { j, fromYZ(e - j, bend) };
	bones[end] = { e, Quaternion::Slerp(bones[joint].rotation, effector.rotation, saturate(effector.rotationWeight)) };
}

Vector3 BodyRig::getEyePosition() const
{
	return bones[Head].position + rotate(bones[Head].rotation, proportions.eyeOffset);
}

int BodyRig::parentOf(int b)
{
	static constexpr int8_t parents[BoneCount] =
	{
		-1,			// Root
		Root,		// Pelvis
		Pelvis,		// Spine
		Spine,		// Chest
		Chest,		// Neck
		Neck,		// Head
		Chest, ClavicleL, UpperArmL, LowerArmL,
		Chest, ClavicleR, UpperArmR, LowerArmR,
		Pelvis, ThighL, CalfL,
		Pelvis, ThighR, CalfR,
	};
	return parents[b];
}

const char* BodyRig::nameOf(int b)
{
	static constexpr const char* names[BoneCount] =
	{
		"root", "pelvis", "spine", "chest", "neck", "head",
		"clavicle_l", "upperarm_l", "lowerarm_l", "hand_l",
		"clavicle_r", "upperarm_r", "lowerarm_r", "hand_r",
		"thigh_l", "calf_l", "foot_l",
		"thigh_r", "calf_r", "foot_r",
	};
	return names[b];
}

void BodyRig::getLocalPose(SkeletalAnimation::Pose& pose) const
{
	pose.resize(BoneCount);

	for (int b = 0; b < BoneCount; b++)
	{
		auto& out = pose[b];
		out.scale = Vector3::One;

		int parent = parentOf(b);
		if (parent < 0)
		{
			out.translation = bones[b].position;
			out.rotation = bones[b].rotation;
			continue;
		}

		Quaternion inv;
		bones[parent].rotation.Inverse(inv);
		out.rotation = then(bones[b].rotation, inv);
		out.translation = rotate(inv, bones[b].position - bones[parent].position);
	}
}
