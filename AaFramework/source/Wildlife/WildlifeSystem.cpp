#include "WildlifeSystem.h"
#include "Birds.h"
#include "Butterflies.h"

#include "Managers/EntityRenderManager.h"

#include <algorithm>
#include <cmath>

namespace
{
	float horizontalDistance(const Vector3& a, const Vector3& b)
	{
		return std::hypot(a.x - b.x, a.z - b.z);
	}

	Vector3 randomRingPoint(const Vector3& center, float minRadius, float maxRadius)
	{
		const float angle = getRandomFloat(0, DirectX::XM_2PI);
		// Square root keeps the points evenly spread over the area.
		const float radius = std::sqrt(getRandomFloat(minRadius * minRadius, maxRadius * maxRadius));
		return center + Vector3(std::cos(angle) * radius, 0, std::sin(angle) * radius);
	}
}

void WildlifeSpecies::applyTransform(const Creature& creature, const ObjectTransformation& transformation, const WildlifeContext& context)
{
	if (auto* component = context.scene.GetComponent<ECS::TransformComponent>(creature.entity))
		component->transformation = transformation;

	// Updated directly instead of through component events, keeping previous matrices for motion vectors.
	if (auto* entity = context.renderManager.getRenderEntity(creature.entity))
		entity->setTransformation(transformation, false);
}

WildlifeSystem::WildlifeSystem(ECS::Scene& s, EntityRenderManager& r, AnimationSystem& a, PhysicsManager& physics, WaterSystem& water)
	: scene(s), renderManager(r), animationSystem(a), world(physics, s, water)
{
	populations[size_t(WildlifeType::Butterfly)].species = std::make_unique<Butterflies>();
	populations[size_t(WildlifeType::Bird)].species = std::make_unique<Birds>();
}

WildlifeSystem::~WildlifeSystem() = default;

void WildlifeSystem::loadResources(GraphicsResources& resources, DirectX::ResourceUploadBatch& batch, ID3D12Device& device)
{
	for (auto& population : populations)
		population.species->loadResources(resources, batch, device);
}

ECS::Entity WildlifeSystem::attach(std::string name, ECS::Entity parent)
{
	manager = renderManager.create(std::move(name), {}, parent);
	scene.AddComponent<ECS::WildlifeSystemComponent>(manager);
	return manager;
}

ECS::Entity WildlifeSystem::createSpawner(WildlifeType type, Vector3 position)
{
	ObjectTransformation transform;
	transform.position = position;

	const auto entity = renderManager.create(std::string(WildlifeTypeNames[size_t(type)]) + " Spawner", transform,
		scene.IsAlive(manager) ? manager : ECS::Entity{});

	ECS::WildlifeSpawnerComponent spawner;
	spawner.type = type;
	if (type == WildlifeType::Bird)
	{
		spawner.count = 3;
		spawner.radius = 10.0f;
	}
	scene.AddComponent(entity, spawner);
	return entity;
}

void WildlifeSystem::setPlayerPosition(std::optional<Vector3> position)
{
	playerPosition = position;
}

void WildlifeSystem::update(float deltaTime, const Camera& camera, UINT frameIndex)
{
	// The settings component may have been moved to another entity in the editor.
	if (!scene.HasComponent<ECS::WildlifeSystemComponent>(manager))
	{
		const auto* storage = scene.FindStorage<ECS::WildlifeSystemComponent>();
		if (storage && !storage->Entities().empty())
			manager = storage->Entities().front();
	}

	const auto* component = scene.GetComponent<ECS::WildlifeSystemComponent>(manager);
	// Copied since creating creatures may move component storage.
	const WildlifeSettings settings = component ? component->settings : WildlifeSettings{};

	const auto cameraPosition = camera.getPosition();

	std::array<Vector3, 2> threats{ cameraPosition };
	size_t threatCount = 1;
	if (playerPosition)
		threats[threatCount++] = *playerPosition;

	const WildlifeContext context{ scene, renderManager, animationSystem, world, settings,
		{ threats.data(), threatCount }, cameraPosition, scene.IsAlive(manager) ? manager : ECS::Entity{}, deltaTime, frameIndex, camera.prepareFrustum() };

	// Drop creatures deleted by someone else.
	for (auto& population : populations)
		std::erase_if(population.creatures, [this](const auto& creature) { return !scene.IsAlive(creature->entity); });

	updateSpawners(context);

	for (size_t i = 0; i < populations.size(); i++)
	{
		updateAmbient(WildlifeType(i), context);

		for (auto& creature : populations[i].creatures)
			populations[i].species->update(*creature, context);

		populations[i].species->syncRender(populations[i].creatures, context);
	}
}

void WildlifeSystem::updateSpawners(const WildlifeContext& context)
{
	std::vector<ECS::Entity> entities;
	if (const auto* storage = scene.FindStorage<ECS::WildlifeSpawnerComponent>())
		entities.assign(storage->Entities().begin(), storage->Entities().end());

	for (auto it = spawners.begin(); it != spawners.end();)
	{
		if (!scene.HasComponent<ECS::WildlifeSpawnerComponent>(it->first))
		{
			destroySpawned(it->first);
			it = spawners.erase(it);
		}
		else
			++it;
	}

	for (const auto entity : entities)
	{
		const auto* component = scene.GetComponent<ECS::WildlifeSpawnerComponent>(entity);
		const auto* transform = scene.GetComponent<ECS::TransformComponent>(entity);
		if (!component || !transform || component->type >= WildlifeType::Count)
			continue;

		const SpawnerState current{ component->type, component->count, component->radius, transform->transformation.position };
		auto [it, added] = spawners.try_emplace(entity, current);
		auto& state = it->second;

		if (!added && (state.type != current.type || state.count != current.count || state.radius != current.radius
			|| Vector3::DistanceSquared(state.position, current.position) > 1.0f))
		{
			destroySpawned(entity);
			state = current;
		}

		const auto& rules = context.settings.spawn(state.type);
		if (horizontalDistance(state.position, context.viewer) > rules.despawnDistance + state.radius)
		{
			destroySpawned(entity);
			continue;
		}

		auto& population = populations[size_t(state.type)];
		int alive = static_cast<int>(std::ranges::count_if(population.creatures,
			[entity](const auto& creature) { return creature->spawner == entity; }));

		// Spread the spawning over frames.
		for (int attempt = 0; attempt < 2 && alive < state.count; attempt++)
		{
			const auto point = randomRingPoint(state.position, 0, state.radius);
			if (auto creature = population.species->spawn(point, context))
			{
				creature->spawner = entity;
				creature->range = state.radius;
				population.creatures.push_back(std::move(creature));
				alive++;
			}
		}
	}
}

void WildlifeSystem::updateAmbient(WildlifeType type, const WildlifeContext& context)
{
	auto& population = populations[size_t(type)];
	const auto& rules = context.settings.spawn(type);
	const bool active = rules.enabled && scene.IsAlive(manager) && scene.HasComponent<ECS::WildlifeSystemComponent>(manager);
	const int target = active ? static_cast<int>(std::round(rules.maxCount * density(type, context.viewer))) : 0;

	int alive = 0;
	std::erase_if(population.creatures, [&](const auto& creature)
	{
		if (creature->spawner != ECS::Entity{})
			return false;

		if (alive >= target || horizontalDistance(creature->position, context.viewer) > rules.despawnDistance)
		{
			destroy(*creature);
			return true;
		}

		alive++;
		return false;
	});

	population.spawnTimer -= context.deltaTime;
	if (alive >= target || population.spawnTimer > 0)
		return;

	// Retried next frame when no attempt succeeds, for example before terrain physics is ready.
	for (int attempt = 0; attempt < 4; attempt++)
	{
		const auto point = randomRingPoint(context.viewer, rules.minSpawnDistance, rules.maxSpawnDistance);
		if (getRandomFloat01() > density(type, point))
			continue;

		if (auto creature = population.species->spawn(point, context))
		{
			population.creatures.push_back(std::move(creature));
			population.spawnTimer = rules.spawnInterval;
			break;
		}
	}
}

float WildlifeSystem::density(WildlifeType type, const Vector3& position) const
{
	return densityProvider ? std::clamp(densityProvider(type, position), 0.0f, 1.0f) : 1.0f;
}

void WildlifeSystem::destroy(Creature& creature)
{
	scene.DestroyEntity(creature.entity);
}

void WildlifeSystem::destroySpawned(ECS::Entity spawner)
{
	for (auto& population : populations)
	{
		std::erase_if(population.creatures, [&](const auto& creature)
		{
			if (creature->spawner != spawner)
				return false;

			destroy(*creature);
			return true;
		});
	}
}

void WildlifeSystem::clear()
{
	for (auto& population : populations)
	{
		for (auto& creature : population.creatures)
			destroy(*creature);

		population.creatures.clear();
		population.spawnTimer = 0;
		population.species->clear(renderManager.getRenderWorld());
	}

	spawners.clear();
}

size_t WildlifeSystem::getCount(WildlifeType type) const
{
	return populations[size_t(type)].creatures.size();
}

size_t WildlifeSystem::getActiveCount(WildlifeType type) const
{
	const auto& population = populations[size_t(type)];
	return population.species->getActiveCount(population.creatures);
}
