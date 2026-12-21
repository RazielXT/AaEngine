#pragma once

#include "Objects/MovableBody.h"
#include "InputHandler.h"
#include "Physics/JoltHeader.h"
#include <Jolt/Physics/Character/CharacterVirtual.h>

class PhysicsManager;
class FirstPersonCamera;

// Parkour style (Mirror's Edge like) first person character built on Jolt CharacterVirtual.
// Controls:
//  W/S/A/D      - move, holding forward continuously builds momentum up to max pace
//  Space        - "up" action: jump, vault, mantle onto ledges, wall run, wall climb, wall kick
//  Shift/Ctrl/C - "down" action: slide while running, crouch, landing roll (press just before landing)
//  Hanging on high ledge: Space climbs up when looking at ledge or jumps off when looking away, down action drops
class PlayerBody : public MovableBody, public InputListener
{
public:

	enum class State
	{
		Ground,
		Air,
		Slide,
		WallRun,
		WallClimb,
		Mantle,
		Hang,
		Roll,
	};

	struct Tuning
	{
		// Body
		float radius = 0.3f;
		float standingHeight = 1.8f;
		float crouchHeight = 1.0f;
		float standingEyeHeight = 1.7f;
		float crouchEyeHeight = 0.85f;
		float mass = 70.0f;
		float maxSlopeAngle = 45.0f;	// degrees, steeper ground makes character slide down
		float maxPushForce = 450.0f;	// N, force used to push dynamic objects
		float heavyObjectMass = 60.0f;	// dynamic bodies at least this heavy can be used for parkour (ledges, walls)

		// Ground movement
		float walkSpeed = 3.5f;			// strafe / backwards speed
		float runSpeed = 6.0f;			// forward speed without momentum
		float maxRunSpeed = 9.0f;		// forward speed with full momentum
		float crouchSpeed = 2.5f;
		float momentumBuildTime = 2.5f;	// seconds of continuous forward running to reach max pace
		float momentumDecay = 1.5f;		// per second when not running forward
		float groundAcceleration = 28.0f;
		float groundDeceleration = 35.0f;
		float overSpeedDeceleration = 5.0f; // bleed of speed above target (keeps momentum from jumps, slides, kicks)

		// Air
		float gravityScale = 1.3f;
		float airAcceleration = 8.0f;
		float jumpSpeed = 5.0f;
		float coyoteTime = 0.15f;
		float jumpBufferTime = 0.2f;

		// Slide
		float slideMinSpeed = 5.0f;
		float slideEndSpeed = 2.5f;
		float slideFriction = 5.0f;
		float slideSteering = 1.2f;		// rad/s

		// Wall run
		float wallRunMinSpeed = 4.5f;
		float wallRunMaxTime = 2.2f;
		float wallRunUpSpeed = 3.5f;
		float wallRunGravityScale = 0.25f;
		float wallRunLateGravityScale = 0.5f;	// used in last third of wall run
		float wallRunMaxFallSpeed = 2.0f;
		float wallRunDetectDistance = 0.6f;
		float wallKickSpeed = 5.0f;
		float wallKickUpSpeed = 5.5f;

		// Wall climb
		float wallClimbSpeed = 5.5f;
		float wallClimbTime = 0.6f;
		float wallClimbHangTime = 0.3f;	// time after climb when wall kick is still possible

		// Ledges
		float mantleMinHeight = 0.45f;
		float mantleMaxHeightGround = 1.5f;
		float mantleMaxHeightAir = 2.0f;
		float mantleRiseSpeed = 4.5f;
		float mantleForwardSpeed = 3.5f;
		float ledgeLookAhead = 0.12f;	// seconds, ledge/wall detection reach grows with speed
		float vaultMaxHeight = 1.25f;
		float vaultMaxDepth = 1.2f;
		float vaultMinSpeed = 4.0f;

		// Ledge hang, high ledges grabbed in air or from wall climb
		float hangMinHeight = 1.4f;		// ledge height above feet when grabbed
		float hangDepth = 1.75f;		// feet below ledge top while hanging
		float hangSnapSpeed = 5.0f;		// speed of moving into hang position
		float hangLookLimit = 175.0f;	// degrees left or right from ledge direction
		float hangReleaseCooldown = 0.6f;

		// Landing
		float lightLandingSpeed = 4.0f;	// impact speed (m/s) below which landing has no stagger
		float mediumLandingSpeedLoss = 0.25f; // fraction of speed lost at the top of medium landing range
		float safeLandingSpeed = 9.5f;	// impact speed (m/s) above which landing needs a roll
		float rollWindow = 0.45f;		// down action pressed at most this long before landing
		float rollDuration = 0.55f;
		float hardLandingStun = 0.7f;

		// View
		float stepRateBase = 1.7f;		// steps per second at zero speed, rises with speed towards max (also drives body gait)
		float stepRatePerSpeed = 0.4f;	// initial rise of step rate per m/s
		float stepRateMax = 3.4f;
		// Head bob is felt most at walk / jog pace and fades out when sprinting for a stable, focused view
		float headBobVertical = 0.055f;
		float headBobSide = 0.03f;
		float headBobPeakSpeed = 3.5f;	// m/s with strongest bob
		float sprintHeadBob = 0.2f;		// bob intensity left at max run speed
		float fovSmoothTime = 0.35f;	// seconds, speed fov changes are spring smoothed
		float climbStepRate = 4.5f;		// hand over hand steps per second
	};
	Tuning tuning;

	PlayerBody(PhysicsManager& physics);
	~PlayerBody();

	// Position is at character feet
	void initialize(Vector3 position);

	void update(float deltaTime, FirstPersonCamera& view);

	bool keyPressed(int key) override;
	bool keyReleased(int key) override;
	bool mousePressed(MouseButton) override { return false; }
	bool mouseReleased(MouseButton) override { return false; }
	bool mouseMoved(int, int) override { return false; }
	bool mouseWheel(float) override { return false; }

	Vector3 getPosition() const override;
	Vector3 getDirection() const override;
	Vector3 getVelocity() const override;

	State getState() const { return state; }
	const char* getStateName() const;
	float getMomentum() const { return momentum; }

	// Read-only movement description for body visuals, refreshed every update
	struct Motion
	{
		State state = State::Air;
		float stateTime{};
		bool grounded{};
		bool crouched{};
		bool stunned{};

		Vector3 position;			// feet
		Vector3 velocity;
		Vector3 groundVelocity;
		Vector3 groundNormal{ 0, 1, 0 };
		Vector3 viewForward{ 0, 0, 1 };	// horizontal
		float lookYaw{};
		float lookPitch{};

		// View effects applied to camera this frame, eye = position + (0, eyeHeight, 0) + eyeOffset
		float eyeHeight{};
		Vector3 eyeOffset;
		float viewPitch{};			// added to look pitch
		float viewRoll{};

		// Footsteps, one step per PI of phase
		float stepPhase{};
		float stepRate{};			// steps per second
		float stepAmount{};			// 0..1 intensity
		// Hand over hand climbing, one reach per PI of phase
		float climbPhase{};
		float climbAmount{};
		float animSide = 1.f;

		Vector3 wallNormal;
		Vector3 wallRunDir;
		Vector3 moveDir;			// slide / roll direction
		float rollProgress{};		// 0..1

		struct
		{
			Vector3 top;
			Vector3 direction;
			bool vault{};
			bool rising{};
			float startY{};
		}
		ledge;

		float height{};				// current capsule height
		float radius{};
	};
	const Motion& getMotion() const { return motion; }

	struct SurfaceHit
	{
		Vector3 point;
		Vector3 normal;
		float distance{};
	};
	// Ray cast against world ignoring this character
	bool raycast(Vector3 origin, Vector3 direction, float length, SurfaceHit& out) const;

private:

	struct Input
	{
		bool forward{}, back{}, left{}, right{};
		bool up{}, down{};
		float upBuffer{};		// time left to consume up action press
		float sinceDownPress = 100.f;
	}
	input;

	struct RayHit
	{
		JPH::Vec3 point;
		JPH::Vec3 normal;
		float distance{};
	};

	struct Ledge
	{
		JPH::Vec3 top;			// point on top surface
		JPH::Vec3 wallNormal;
		JPH::Vec3 direction;	// horizontal direction to move over the ledge
		bool canVault{};
		bool needsCrouch{};
	};

	// State updates, return desired velocity
	JPH::Vec3 updateGround(float dt);
	JPH::Vec3 updateAir(float dt);
	JPH::Vec3 updateSlide(float dt);
	JPH::Vec3 updateWallRun(float dt);
	JPH::Vec3 updateWallClimb(float dt);
	JPH::Vec3 updateMantle(float dt);
	JPH::Vec3 updateHang(float dt);
	JPH::Vec3 updateRoll(float dt);

	void setState(State);
	// Request current frame to be evaluated again in new state
	JPH::Vec3 reevaluate() { reevaluateState = true; return JPH::Vec3::sZero(); }
	bool reevaluateState{};
	void onLanded(float impactSpeed);

	bool tryUpAction(bool fromGround);
	bool tryLedge(JPH::Vec3 direction, float maxHeight, bool allowVault, bool allowHang);
	bool tryWallRun();
	bool tryWallClimb();
	JPH::Vec3 jump(JPH::Vec3 velocity);

	bool findLedge(JPH::Vec3 direction, float minHeight, float maxHeight, float reach, Ledge& out) const;
	bool findWall(JPH::Vec3 origin, JPH::Vec3 direction, float length, RayHit& out) const;
	bool castRay(JPH::Vec3 origin, JPH::Vec3 direction, float length, RayHit& out) const;
	bool shapeFits(const JPH::Shape* shape, JPH::Vec3 feetPosition) const;

	bool setCrouched(bool crouch);

	JPH::Vec3 horizontal(JPH::Vec3 v) const { return JPH::Vec3(v.GetX(), 0, v.GetZ()); }
	// Horizontal velocity re-projected onto ground plane keeping its magnitude
	JPH::Vec3 alongGround(JPH::Vec3 h) const;
	// Current horizontal movement relative to ground, measured along ground plane
	JPH::Vec3 groundRelativeVelocity() const;
	JPH::Vec3 feet() const;
	JPH::Vec3 gravity() const;
	float targetRunSpeed() const;
	float speedToMomentum(float speed) const;

	void updateView(float dt, FirstPersonCamera& view);
	void updateMotion(const FirstPersonCamera& view);
	Motion motion;

	PhysicsManager& physics;

	JPH::Ref<JPH::CharacterVirtual> character;
	JPH::RefConst<JPH::Shape> standingShape;
	JPH::RefConst<JPH::Shape> crouchingShape;
	bool crouched{};

	State state = State::Air;
	float stateTime{};

	JPH::Vec3 velocity = JPH::Vec3::sZero();
	JPH::Vec3 wishDir = JPH::Vec3::sZero();
	JPH::Vec3 viewForward = JPH::Vec3(0, 0, 1);	// horizontal look direction
	JPH::Vec3 viewRight = JPH::Vec3(1, 0, 0);
	JPH::Vec3 lastHorizontalDir = JPH::Vec3(0, 0, 1);
	float forwardInput{};

	float momentum{};
	float coyoteTimer{};
	float stunTimer{};
	float airTime{};
	bool wallClimbAvailable = true;

	// Wall interaction
	JPH::Vec3 wallNormal = JPH::Vec3::sZero();
	JPH::Vec3 wallRunDir = JPH::Vec3::sZero();
	float wallRunSpeed{};
	float wallClimbApproachSpeed{};
	JPH::Vec3 lastWallNormal = JPH::Vec3::sZero();
	float lastWallTimer{};

	// Mantle / vault
	Ledge ledge;
	float ledgeCooldown{};
	bool mantleRising{};
	float mantleSpeed{};
	float mantleApproachSpeed{};
	JPH::Vec3 hangPosition = JPH::Vec3::sZero();	// feet while hanging

	// Roll / slide
	JPH::Vec3 moveDir = JPH::Vec3::sZero();
	float moveSpeed{};

	// View effects
	float headBobPhase{};
	float headBobAmount{};
	float climbPhase{};
	float landingDip{};
	float landingDipVelocity{};
	float fovBoost{};
	float fovBoostVelocity{};
	float viewRoll{};
	float viewPitch{};
	float climbAmount{};
	float animSide = 1.f;	// alternates for asymmetric animations
	float mantleStartY{};

	// Landing stagger, intensity 0 (light) .. 1 (medium) .. 2 (hard stumble)
	struct LandingAnim
	{
		float time{};
		float duration{};
		float pitch{};
		float roll{};
		float drop{};
		float sway{};
		float shake{};
	}
	landingAnim;
	void startLandingAnim(float intensity);
	float eyeHeight{};
	float pendingTurn{};

	Vector3 cachedPosition;
	Vector3 cachedDirection{ 0, 0, 1 };
	Vector3 cachedVelocity;
};
