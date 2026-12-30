#include "WildlifeWorld.h"

#include "Physics/PhysicsManager.h"
#include "Managers/WaterSystem.h"

#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/RayCast.h>

#include <cmath>

using namespace JPH;
// Expects the JPH namespace to be in scope.
#include <Samples/Layers.h>

namespace
{
	// Matches the layers TerrainPhysics uses for heightfields.
	constexpr BroadPhaseLayer::Type TerrainBroadPhaseLayer = 0;
	constexpr ObjectLayer TerrainObjectLayer = 4;

	constexpr float ProbeHeight = 5000.0f;
}

WildlifeWorld::WildlifeWorld(PhysicsManager& p, ECS::Scene& s, WaterSystem& w) : physics(p), scene(s), water(w)
{
}

std::optional<WildlifeWorld::Ground> WildlifeWorld::findGround(Vector3 position) const
{
	const RRayCast ray(RVec3(position.x, ProbeHeight, position.z), Vec3(0, -ProbeHeight * 2, 0));
	RayCastResult hit;
	if (!physics.system->GetNarrowPhaseQuery().CastRay(ray, hit,
		SpecifiedBroadPhaseLayerFilter(BroadPhaseLayer(TerrainBroadPhaseLayer)),
		SpecifiedObjectLayerFilter(TerrainObjectLayer)))
		return std::nullopt;

	const RVec3 point = ray.GetPointOnRay(hit.mFraction);
	BodyLockRead lock(physics.system->GetBodyLockInterface(), hit.mBodyID);
	if (!lock.Succeeded())
		return std::nullopt;

	const Vec3 normal = lock.GetBody().GetWorldSpaceSurfaceNormal(hit.mSubShapeID2, point);
	return Ground{ { float(point.GetX()), float(point.GetY()), float(point.GetZ()) },
		{ normal.GetX(), normal.GetY(), normal.GetZ() } };
}

std::optional<WildlifeWorld::Ground> WildlifeWorld::findSuitableGround(Vector3 position, float maxSlopeDegrees) const
{
	auto ground = findGround(position);
	if (!ground || ground->normal.y < std::cos(DirectX::XMConvertToRadians(maxSlopeDegrees)) || isUnderWater(ground->position))
		return std::nullopt;

	return ground;
}

bool WildlifeWorld::isPathClear(Vector3 from, Vector3 to) const
{
	const Vector3 delta = to - from;
	const RRayCast ray(RVec3(from.x, from.y, from.z), Vec3(delta.x, delta.y, delta.z));
	RayCastResult hit;
	return !physics.system->GetNarrowPhaseQuery().CastRay(ray, hit,
		physics.system->GetDefaultBroadPhaseLayerFilter(Layers::MOVING),
		physics.system->GetDefaultLayerFilter(Layers::MOVING));
}

bool WildlifeWorld::isUnderWater(Vector3 position) const
{
	const auto entity = water.getEntity();
	if (!scene.IsAlive(entity))
		return false;

	const auto* transform = scene.GetComponent<ECS::TransformComponent>(entity);
	if (!transform)
		return false;

	const auto& plane = transform->transformation;
	return position.y < plane.position.y + 0.1f
		&& std::abs(position.x - plane.position.x) < plane.scale.x * 0.5f
		&& std::abs(position.z - plane.position.z) < plane.scale.z * 0.5f;
}
