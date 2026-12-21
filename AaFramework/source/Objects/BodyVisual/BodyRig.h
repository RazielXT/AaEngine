#pragma once

#include "Utils/MathUtils.h"
#include "Resources/Animation/SkeletalAnimation.h"
#include <array>

namespace BodyMath
{
	// Rotation mapping local X/Y/Z axes to given orthonormal world axes
	Quaternion fromBasis(Vector3 x, Vector3 y, Vector3 z);
	// Basis with exact Y axis and Z axis as close as possible to hint
	Quaternion fromYZ(Vector3 y, Vector3 zHint);
	// Basis with exact Z axis and Y axis as close as possible to hint
	Quaternion fromZY(Vector3 z, Vector3 yHint);
	Quaternion axisAngle(Vector3 axis, float angle);
	Quaternion yawRotation(Vector3 forward);
	// Rotation applied first, then second
	inline Quaternion then(const Quaternion& first, const Quaternion& second) { return first * second; }
	inline Vector3 rotate(const Quaternion& q, const Vector3& v) { return Vector3::Transform(v, q); }
	inline float saturate(float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); }
	inline float smooth01(float v) { v = saturate(v); return v * v * (3.f - 2.f * v); }
	// Frame rate independent exponential approach
	inline float dampFactor(float rate, float dt) { return 1.f - expf(-rate * dt); }
}

// Minimal procedurally posed humanoid: FK torso with optional head lock, analytic 2-bone IK limbs.
// Bones are ordered parents first, compatible with SkeletalAnimation::Pose.
class BodyRig
{
public:

	enum Bone : uint8_t
	{
		Root,
		Pelvis,
		Spine,
		Chest,
		Neck,
		Head,
		ClavicleL, UpperArmL, LowerArmL, HandL,
		ClavicleR, UpperArmR, LowerArmR, HandR,
		ThighL, CalfL, FootL,
		ThighR, CalfR, FootR,
		BoneCount
	};

	enum Limb : uint8_t
	{
		ArmL,
		ArmR,
		LegL,
		LegR,
		LimbCount
	};

	static constexpr bool isLeft(int l) { return l == ArmL || l == LegL; }
	static constexpr bool isArm(int l) { return l == ArmL || l == ArmR; }

	// Distances in meters, standing eye height ~1.7
	struct Proportions
	{
		float pelvisHeight = 0.95f;		// neutral standing pelvis above feet
		float hipWidth = 0.1f;			// half distance between hip joints
		float hipDrop = 0.05f;			// hip joints below pelvis
		float spineLength = 0.12f;		// pelvis -> spine
		float chestLength = 0.2f;		// spine -> chest
		float neckBase = 0.24f;			// chest -> neck
		float neckLength = 0.1f;		// neck -> head
		Vector3 eyeOffset{ 0, 0.1f, 0.09f };	// head -> eyes, in head space
		float shoulderWidth = 0.19f;	// half distance between shoulder joints
		float shoulderHeight = 0.18f;	// shoulder joints above chest
		float upperArm = 0.29f;
		float lowerArm = 0.27f;
		float thigh = 0.45f;
		float calf = 0.44f;
		float ankleHeight = 0.08f;		// ankle above sole

		float eyeAbovePelvis() const { return spineLength + chestLength + neckBase + neckLength + eyeOffset.y; }
		float shoulderBelowEye() const { return neckBase + neckLength + eyeOffset.y - shoulderHeight; }
		float armLength() const { return upperArm + lowerArm; }
		float legLength() const { return thigh + calf; }
	};
	Proportions proportions;

	// Fraction of chain length where IK starts to ease out instead of snapping straight
	float ikSoftness = 0.04f;

	struct Effector
	{
		Vector3 position;			// wrist / ankle target
		Quaternion rotation;		// hand / foot orientation
		Vector3 pole{ 0, 0, 1 };	// direction the elbow / knee bends towards
		float rotationWeight = 1.f;	// 0 = continue lower limb direction
		// Target = position + anchorWeight * limb anchor (shoulder / hip), 1 makes position an offset from anchor.
		// Linear in weight, so blending position and weight together blends the final targets.
		float anchorWeight{};
	};

	// Everything in world space unless noted
	struct Input
	{
		Vector3 rootPosition;		// between feet on the ground
		Quaternion rootRotation;	// facing

		Vector3 pelvisOffset;		// root space
		Quaternion pelvisRotation;	// root space
		Quaternion spineRotation;	// pelvis space
		Quaternion chestRotation;	// spine space

		Quaternion headRotation;
		float headFollowChest{};	// 0 = headRotation, 1 = follow chest orientation

		// Shift whole torso so neck ends below eyes at this position
		Vector3 eyePosition;
		float headLock{};

		std::array<Effector, LimbCount> limbs;
	};

	struct BoneTransform
	{
		Vector3 position;
		Quaternion rotation;
	};

	void solve(const Input& input);

	const BoneTransform& get(int b) const { return bones[b]; }
	Vector3 getEyePosition() const;

	static int parentOf(int b);	// -1 for root
	static const char* nameOf(int b);

	// Bone local transforms relative to parents, usable for skinning with matching skeleton
	void getLocalPose(SkeletalAnimation::Pose& pose) const;

private:

	void solveLimb(Bone anchor, Bone joint, Bone end, float upper, float lower, const Effector& effector);

	std::array<BoneTransform, BoneCount> bones;
};
