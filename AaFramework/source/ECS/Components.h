#pragma once

#include "ComponentStorage.h"
#include "Scene/RenderWorld.h"
#include "../Wildlife/WildlifeSettings.h"

#include <functional>
#include <map>
#include <string>
#include <vector>

class MaterialInstance;
class VertexBufferModel;

namespace ECS
{
	enum class PhysicsMotionType
	{
		Static,
		Kinematic,
		Dynamic
	};

	enum class ColliderType
	{
		Box,
		Sphere,
		Cylinder,
		Convex,
		Mesh
	};

	struct NameComponent
	{
		std::string name;
	};

	struct TransformComponent
	{
		ObjectTransformation transformation;
	};

	struct ParentComponent
	{
		Entity parent;
	};

	struct PlacedAssetComponent
	{
		std::string path;
	};

	struct RenderComponent
	{
		VertexBufferModel* model{};
		MaterialInstance* material{};
		EntityCreateProperties properties;
	};

	struct RigidBodyComponent
	{
		PhysicsMotionType motionType = PhysicsMotionType::Static;
		float mass = 0.0f;
		float friction = 0.5f;
		float restitution = 0.3f;
		float linearDamping = 0.1f;
		float angularDamping = 0.2f;
		Vector3 velocity{};
	};

	struct ColliderComponent
	{
		ColliderType type = ColliderType::Box;
		Vector3 extents{};
		Vector3 offset{};
		float radius = 0.5f;
		float height = 1.0f;
		VertexBufferModel* model{};
	};

	struct WaterComponent
	{
		bool updateSimulation = true;
		bool updateLod = true;
		std::string heightTexture;
		float minimumHeightOffset = 0.0f;
		float maximumHeightOffset = 50.0f;
	};

	struct TerrainComponent
	{
		bool updateLod = true;
	};

	struct VegetationComponent
	{
		bool updating = true;
	};

	struct GrassComponent
	{
		bool updating = true;
	};

	struct InstancingComponent
	{
		bool updating = true;
	};

	struct InstanceGroupComponent
	{
		UINT groupId{};
		bool heightmapPlaced{};
	};

	struct InstanceComponent
	{
		ObjectId objectId;
	};

	// Changing the clip cross-fades to it; an empty clip fades out to the bind pose.
	struct AnimationComponent
	{
		std::string clip;
		bool loop = true;
		float speed = 1.0f;
		float crossFadeDuration = 0.25f;
		// Per-clip base playback speeds (defaults to 1.0), multiplied by speed.
		std::map<std::string, float, std::less<>> clipSpeeds;
	};

	// Scene-wide wildlife population around the camera.
	struct WildlifeSystemComponent
	{
		WildlifeSettings settings;
	};

	// Keeps placed wildlife around the entity while the camera is in species range.
	struct WildlifeSpawnerComponent
	{
		WildlifeType type = WildlifeType::Butterfly;
		int count = 8;
		float radius = 5.0f;
	};

	enum class RenderBindingOwnership
	{
		Component,
		External
	};

	struct RenderBinding
	{
		RenderEntity* entity{};
		ObjectId objectId;
		std::string role;
		RenderBindingOwnership ownership = RenderBindingOwnership::External;
		bool syncTransform = true;
	};

	struct EntityRenderInfoComponent
	{
		std::vector<RenderBinding> bindings;
	};
}
