#pragma once

#include "Objects/BodyVisual/BodyRig.h"
#include "Objects/PlayerBody.h"

// Builds procedural rig input from player movement.
// Every state produces a root space pose, state changes crossfade from the last output pose.
class BodyPoseDriver
{
public:

	struct Settings
	{
		bool firstPerson = true;
		float lookDownPushBack = 0.15f;	// first person, move torso behind eyes when looking down to keep feet visible
		float transitionTime = 0.2f;
		float turnRate = 14.f;			// body yaw follow speed
		float maxTurnSpeed = 10.f;		// rad/s, limits body catching up with view
		float maxStanceTravel = 0.9f;	// longest planted foot travel, faster strides shorten ground contact instead
		float walkLift = 0.1f;
		float runLift = 0.25f;
		float handSwingTime = 0.14f;	// climbing reach duration
		float crouchEyeHeight = 0.85f;	// eye height where torso is fully bent

		// Turning in place, standing feet stay planted and step when needed
		float turnInPlaceAngle = 0.87f;	// body yaw difference from view that triggers stepping (radians)
		float maxTurnStepAngle = 1.75f;	// largest body rotation per step sequence
		float turnStepTime = 0.35f;		// duration of step sequence, faster for larger turns
		float standStepDistance = 0.25f;	// planted foot distance from rest position that triggers repositioning
		float turnStepLift = 0.07f;
		float maxUpperBodyTwist = 1.2f;	// torso twist towards view when body lags behind

		// Arms swinging around shoulders, radians
		float walkArmSwing = 0.35f;
		float runArmSwing = 0.75f;
		float walkElbowBend = 0.25f;
		float runElbowBend = 1.45f;
		float jumpLeadReach = 0.3f;		// extra forward reach of the lead foot when jumping forward
	};
	Settings settings;

	void reset();
	void update(float dt, const PlayerBody& body, const BodyRig& rig, BodyRig::Input& out);

private:

	using State = PlayerBody::State;

	// Root space pose, limbs are wrist / ankle targets
	struct Pose
	{
		Vector3 pelvisOffset;
		Quaternion pelvis;
		Quaternion spine;
		Quaternion chest;
		float headLock = 1.f;
		float headFollowChest{};

		struct Limb
		{
			Vector3 position;
			Quaternion rotation;
			Vector3 pole{ 0, 0, 1 };
			float rotationWeight{};	// 0 = hand / foot continues limb direction
			float anchorWeight{};	// 1 = position is offset from shoulder / hip (root orientation)
		};
		std::array<Limb, BodyRig::LimbCount> limbs;
	};

	struct Context
	{
		const PlayerBody& body;
		const PlayerBody::Motion& m;
		const BodyRig::Proportions& p;
		const BodyRig& rig;	// solved in previous frame
		float dt;
		Vector3 rootPos;
		Quaternion rootRot;
		Quaternion rootInv;
		Vector3 forward;
		Vector3 right;

		float pelvisY() const;
		float shoulderY() const;
		Vector3 toLocal(Vector3 world) const;
		Vector3 toLocalDir(Vector3 world) const;
		Vector3 toWorld(Vector3 local) const;
	};

	Vector3 targetFacing(const PlayerBody::Motion& m) const;

	// Stride cycle shared by running on ground and walls, index 0 = left leg
	struct Gait
	{
		float along[2]{};	// foot offset along movement direction
		float lift[2]{};
		float swing[2]{};	// -1 back .. 1 forward
		float armSwing[2]{};	// smooth pendulum of the leg swing, zero velocity at extremes
		Vector3 dir{ 0, 0, 1 };
		float amount{};
		float run{};
	};
	Gait computeGait(const Context& c, Vector3 localVelocity) const;

	void poseGround(const Context& c, Pose& pose);
	void poseAir(const Context& c, Pose& pose);
	void poseWallRun(const Context& c, Pose& pose);
	void poseWallClimb(const Context& c, Pose& pose);
	void poseMantle(const Context& c, Pose& pose);
	void poseHang(const Context& c, Pose& pose);
	void poseSlide(const Context& c, Pose& pose);
	void poseRoll(const Context& c, Pose& pose);

	void neutralPose(const Context& c, Pose& pose) const;
	// Hand offset from shoulder for arm swinging around shoulder, positive angles forward
	static Vector3 armOffset(const BodyRig::Proportions& p, float side, float swingAngle, float elbowBend, float outward);
	// Foot on the ground below given root space position
	void snapFoot(const Context& c, Pose::Limb& foot, float lift) const;
	// Projects root space position onto wall plane, keeps distance from it
	Vector3 onWall(const Context& c, Vector3 local, Vector3 wallPoint, Vector3 wallNormal, float gap) const;
	bool findWall(const Context& c, Vector3 originLocal, Vector3& point, Vector3& normal) const;

	static Pose blend(const Pose& a, const Pose& b, float w);

	bool initialized{};
	State lastState = State::Air;
	Pose output;
	Pose fadeFrom;
	float fadeTime = 1e3f;
	Quaternion rootRotation;

	// Continuous body dynamics
	Vector3 lastVelocity;
	Vector3 acceleration;
	float lean{};
	float sideLean{};

	// Climbing hands latched to wall
	struct HandLatch
	{
		bool planted{};
		float t{};
		Vector3 from;
		Vector3 position;
	};
	std::array<HandLatch, 2> hands;
	float latchWeight[2]{};

	// Standing feet planted in world, turn in place moves them in steps
	struct StandFoot
	{
		Vector3 position;
		Quaternion rotation;
		Vector3 stepFrom;
		Quaternion stepFromRotation;
	};
	std::array<StandFoot, 2> standFeet;
	float standTarget{};	// 1 when standing still on ground
	float standWeight{};
	bool groundEntered{};

	struct TurnStep
	{
		bool active{};
		float t{};
		float duration{};
		float fromYaw{};
		float targetYaw{};
		float viewOffset{};	// whole turns removed from view yaw at sequence start
		int lead{};
	}
	turnStep;
	float upperTwist{};

	// Continuous (unwrapped) yaw angles
	float viewYaw{};
	float lastRawViewYaw{};
	float bodyYaw{};
	// Body to view yaw difference in turning direction, limited to 1.5 turn
	float viewDelta() const;

	// Returns lift of each foot
	std::array<float, 2> updateStandFeet(const Context& c, const std::array<Pose::Limb, 2>& rest);
	void updateRootRotation(float dt, const PlayerBody::Motion& m);
};
