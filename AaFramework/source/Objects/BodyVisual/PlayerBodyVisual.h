#pragma once

#include "Objects/BodyVisual/BodyRig.h"
#include "Objects/BodyVisual/BodyPoseDriver.h"
#include <vector>

class RenderWorld;
class RenderEntity;
struct GraphicsResources;
class PlayerBody;

// Player body made of primitives attached to procedural rig, gives visual cues of movement.
// In first person the head is rendered only into shadows to keep it out of view.
class PlayerBodyVisual
{
public:

	PlayerBodyVisual(RenderWorld& world, GraphicsResources& resources);
	~PlayerBodyVisual();

	void update(float dt, const PlayerBody& body, bool firstPerson);

	BodyRig rig;
	BodyPoseDriver driver;

private:

	struct Part
	{
		RenderEntity* entity{};
		BodyRig::Bone bone{};
		BodyRig::Bone end = BodyRig::BoneCount;	// cylinder from bone to end when set
		Vector3 size;			// segments use x/z as diameter, length from bones
		Vector3 offset;			// bone space center
		bool firstPersonHidden{};
		Vector3 meshCenter;
		Vector3 meshSize;
	};
	std::vector<Part> parts;

	RenderWorld& world;
	BodyRig::Input input;
	bool hiddenParts{};
};
