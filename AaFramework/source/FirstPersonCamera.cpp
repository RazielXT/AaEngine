#include "FirstPersonCamera.h"
#include "Objects/MovableBody.h"
#include <algorithm>
#include "Physics/PhysicsManager.h"

FirstPersonCamera::FirstPersonCamera(Camera& camera, PhysicsManager& ph) : CameraHandler(camera), physics(ph)
{
}

void FirstPersonCamera::activate(TargetViewport& viewport)
{
	yaw = -camera.getYaw();
	pitch = camera.getPitch();

	CameraHandler::activate(viewport);
}

void FirstPersonCamera::deactivate(TargetViewport& viewport)
{
	applyFov(baseFov);
	CameraHandler::deactivate(viewport);
}

void FirstPersonCamera::setTarget(MovableBody* body)
{
	target = body;
}

Vector3 FirstPersonCamera::getForwardDirection() const
{
	// Horizontal forward only (no pitch component for movement)
	float cosYaw = cosf(yaw);
	float sinYaw = sinf(yaw);
	return Vector3(sinYaw, 0, cosYaw);
}

Vector3 FirstPersonCamera::getLookDirection() const
{
	float cosP = cosf(pitch);
	return Vector3(sinf(yaw) * cosP, sinf(pitch), cosf(yaw) * cosP);
}

void FirstPersonCamera::turn(float angle, float duration)
{
	turnRemaining = angle;
	turnRate = duration > 0 ? fabs(angle) / duration : FLT_MAX;
}

void FirstPersonCamera::applyFov(float fov)
{
	if (fabs(fov - currentFov) < 0.01f)
		return;

	auto& params = camera.getParams();
	camera.setPerspectiveCamera(fov, params.aspectRatio, params.nearZ, params.farZ);
	currentFov = fov;
}

void FirstPersonCamera::onViewportResize(UINT width, UINT height)
{
	CameraHandler::onViewportResize(width, height);
	currentFov = 0; // force reapply
}

void FirstPersonCamera::update(float time)
{
	if (turnRemaining != 0)
	{
		float step = std::min(fabs(turnRemaining), turnRate * time);
		step = turnRemaining > 0 ? step : -step;
		yaw += step;
		turnRemaining -= step;
		if (fabs(turnRemaining) < 1e-4f)
			turnRemaining = 0;
	}

	if (!target)
		return;

	applyFov(baseFov + (hasEffects ? effects.fovOffset : 0.f));

	Vector3 bodyPos = target->getPosition();

	if (thirdPerson)
	{
		Vector3 lookDir = getLookDirection();

		// Camera behind and above the player
		Vector3 forward = getForwardDirection();
		Vector3 right = Vector3::Up.Cross(forward);
		right.Normalize();

		Vector3 camPos = bodyPos
			+ Vector3::Up * thirdPersonOffset.y
			+ forward * thirdPersonOffset.z
			+ right * thirdPersonOffset.x;

		Vector3 target = bodyPos + Vector3::Up * eyeHeight + lookDir * 2.0f;

		auto finalCamPos = limitCameraPosition(physics, camPos, target);

		camera.setPosition(finalCamPos);
		camera.lookAt(target);
	}
	else
	{
		float totalPitch = pitch;
		float roll = 0;
		Vector3 eyePos = bodyPos;

		if (hasEffects)
		{
			totalPitch += effects.pitch;
			roll = effects.roll;
			eyePos += effects.offset;
			eyePos.y += effects.eyeHeight;
		}
		else
			eyePos.y += eyeHeight;

		float cosP = cosf(totalPitch);
		Vector3 lookDir(sinf(yaw) * cosP, sinf(totalPitch), cosf(yaw) * cosP);
		lookDir.Normalize();

		// Look direction is built with fixed world up, when looking "over the top" view is upside down
		if (cosP < 0)
			roll += XM_PI;

		camera.setPosition(eyePos);
		camera.lookAt(eyePos + lookDir);

		if (roll != 0)
			camera.roll(roll);
	}
}

bool FirstPersonCamera::mouseMoved(int x, int y)
{
	yaw += x * sensitivity;
	pitch -= y * sensitivity;
	pitch = std::clamp(pitch, -maxPitch, maxPitch);

	return true;
}

bool FirstPersonCamera::mousePressed(MouseButton)
{
	return true;
}

bool FirstPersonCamera::mouseReleased(MouseButton)
{
	return true;
}
