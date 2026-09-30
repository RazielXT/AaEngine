#pragma once

class PhysicsUpdater
{
public:

	virtual void updatePhysics(float dt) = 0;
	virtual void afterPhysics(float dt) {}
};