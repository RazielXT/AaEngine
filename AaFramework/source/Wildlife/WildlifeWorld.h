#pragma once

#include "Utils/MathUtils.h"

#include <optional>

class PhysicsManager;
class WaterSystem;
namespace ECS { class Scene; }

// World queries shared by all wildlife species.
class WildlifeWorld
{
public:

	WildlifeWorld(PhysicsManager& physics, ECS::Scene& scene, WaterSystem& water);

	struct Ground
	{
		Vector3 position;
		Vector3 normal;
	};

	// Terrain under the position (its height is ignored). Empty while terrain physics is not resident.
	std::optional<Ground> findGround(Vector3 position) const;
	// Ground that is flat enough and not under water.
	std::optional<Ground> findSuitableGround(Vector3 position, float maxSlopeDegrees) const;
	bool isPathClear(Vector3 from, Vector3 to) const;

private:

	bool isUnderWater(Vector3 position) const;

	PhysicsManager& physics;
	ECS::Scene& scene;
	WaterSystem& water;
};
