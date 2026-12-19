#pragma once

#include "CameraHandler.h"
#include "InputHandler.h"

class MovableBody;
class PhysicsManager;

class FirstPersonCamera : public CameraHandler
{
public:

	FirstPersonCamera(Camera& camera, PhysicsManager& physics);

	void update(float time) override;

	void activate(TargetViewport&) override;
	void deactivate(TargetViewport&) override;

	void setTarget(MovableBody* body);

	bool mouseMoved(int x, int y) override;
	bool mousePressed(MouseButton button) override;
	bool mouseReleased(MouseButton button) override;

	float getYaw() const { return yaw; }
	float getPitch() const { return pitch; }
	Vector3 getForwardDirection() const;
	Vector3 getLookDirection() const;

	// Procedural view effects driven by the controlled body (first person only, except fov)
	struct ViewEffects
	{
		float eyeHeight = 1.7f;	// above body position
		Vector3 offset;			// additional world offset (bob, landing dip)
		float pitch = 0;		// added to look pitch, can exceed +-90 degrees (e.g. roll animation)
		float roll = 0;
		float fovOffset = 0;
	};
	void setViewEffects(const ViewEffects& e) { effects = e; hasEffects = true; }

	// Smoothly rotate yaw by angle over duration
	void turn(float angle, float duration);

	// Keep yaw within center +- maxOffset, view can't cross the opposite direction
	void setYawLimit(float centerYaw, float maxOffset);
	void clearYawLimit() { yawLimited = false; }

	// Default eye height offset above the body position, when no effects are set
	float eyeHeight = 1.7f;
	float baseFov = 70.f;

	// Third person offset (0 = first person, negative = behind)
	bool thirdPerson = false;
	Vector3 thirdPersonOffset{ 0, 2.5f, -4.f };

private:

	PhysicsManager& physics;
	MovableBody* target{};

	float yaw{};
	float pitch{};
	float sensitivity = 0.003f;

	ViewEffects effects;
	bool hasEffects{};

	float turnRemaining{};
	float turnRate{};

	bool yawLimited{};
	float yawLimitCenter{};
	float yawLimitOffset{};
	void applyYawLimit();

	float currentFov{};
	void applyFov(float fov);
	void onViewportResize(UINT width, UINT height) override;

	static constexpr float maxPitch = 1.4f; // ~80 degrees
};
