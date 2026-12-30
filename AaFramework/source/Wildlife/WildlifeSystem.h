#pragma once

#include "WildlifeSpecies.h"

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

class PhysicsManager;
class WaterSystem;
class Camera;

// Owns wildlife lifetime: keeps populations around the camera and at placed spawners.
// Species specific behaviour lives in the WildlifeSpecies implementations.
class WildlifeSystem
{
public:

	WildlifeSystem(ECS::Scene& scene, EntityRenderManager& renderManager, AnimationSystem& animationSystem,
		PhysicsManager& physics, WaterSystem& water);
	~WildlifeSystem();

	void loadResources(GraphicsResources& resources, DirectX::ResourceUploadBatch& batch, ID3D12Device& device);
	// Creates the entity holding the scene wide settings.
	ECS::Entity attach(std::string name, ECS::Entity parent = {});
	ECS::Entity createSpawner(WildlifeType type, Vector3 position);

	// Additional position that startles animals, besides the camera.
	void setPlayerPosition(std::optional<Vector3> position);
	void update(float deltaTime, const Camera& camera, UINT frameIndex = 0);
	// Destroys all creatures; call before the scene or its models are released.
	void clear();

	size_t getCount(WildlifeType type) const;
	size_t getActiveCount(WildlifeType type) const;

	// Relative population at a world position (0 - 1), meant for biome rules. Uniform when unset.
	std::function<float(WildlifeType, const Vector3&)> densityProvider;

private:

	struct Population
	{
		std::unique_ptr<WildlifeSpecies> species;
		std::vector<std::unique_ptr<Creature>> creatures;
		float spawnTimer{};
	};

	struct SpawnerState
	{
		WildlifeType type{};
		int count{};
		float radius{};
		Vector3 position;
	};

	float density(WildlifeType type, const Vector3& position) const;
	void updateSpawners(const WildlifeContext& context);
	void updateAmbient(WildlifeType type, const WildlifeContext& context);
	void destroy(Creature& creature);
	void destroySpawned(ECS::Entity spawner);

	ECS::Scene& scene;
	EntityRenderManager& renderManager;
	AnimationSystem& animationSystem;
	WildlifeWorld world;

	std::array<Population, size_t(WildlifeType::Count)> populations;
	std::unordered_map<ECS::Entity, SpawnerState, ECS::EntityHash> spawners;
	std::optional<Vector3> playerPosition;
	ECS::Entity manager;
};
