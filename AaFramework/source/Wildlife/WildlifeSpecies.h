#pragma once

#include "WildlifeSettings.h"
#include "WildlifeWorld.h"
#include "../ECS/Scene.h"

#include <DirectXCollision.h>
#include <memory>
#include <span>

class AnimationSystem;
class EntityRenderManager;
class RenderWorld;
struct GraphicsResources;
struct ObjectTransformation;
struct ID3D12Device;

namespace DirectX
{
	class ResourceUploadBatch;
}

// Species subclasses extend this with their own movement state.
struct Creature
{
	virtual ~Creature() = default;

	ECS::Entity entity;
	// Set for creatures placed by a spawner; they follow its range instead of the camera ring.
	ECS::Entity spawner;
	// Spawner radius; unused by camera ring creatures.
	float range{};
	Vector3 home;
	Vector3 position;
};

struct WildlifeContext
{
	ECS::Scene& scene;
	EntityRenderManager& renderManager;
	AnimationSystem& animationSystem;
	const WildlifeWorld& world;
	const WildlifeSettings& settings;
	// Camera and player positions that can startle animals.
	std::span<const Vector3> threats;
	Vector3 viewer;
	ECS::Entity parent;
	float deltaTime{};
	UINT frameIndex{};
	DirectX::BoundingFrustum viewerFrustum{};
};

class WildlifeSpecies
{
public:

	virtual ~WildlifeSpecies() = default;

	virtual void loadResources(GraphicsResources& resources, DirectX::ResourceUploadBatch& batch, ID3D12Device& device) = 0;
	// Returns null when the position is unsuitable.
	virtual std::unique_ptr<Creature> spawn(Vector3 position, const WildlifeContext& context) = 0;
	virtual void update(Creature& creature, const WildlifeContext& context) = 0;
	virtual void syncRender(std::span<const std::unique_ptr<Creature>> creatures, const WildlifeContext& context) {}
	virtual size_t getActiveCount(std::span<const std::unique_ptr<Creature>> creatures) const { return creatures.size(); }
	virtual void clear(RenderWorld& renderWorld) {}

protected:

	static void applyTransform(const Creature& creature, const ObjectTransformation& transformation, const WildlifeContext& context);
};
