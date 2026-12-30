#include "SceneState.h"

#include "ApplicationCore.h"
#include "AssetLoader.h"
#include "ECS/Components.h"
#include "Managers/EntityRenderManager.h"
#include "ResourceUploadBatch.h"
#include "Scene/Camera.h"
#include "Utils/Logger.h"

#define PUGIXML_HEADER_ONLY
#include "pugixml.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <format>
#include <vector>

namespace
{
	struct EntityState
	{
		std::string name;
		ObjectTransformation transform;
		size_t parent = static_cast<size_t>(-1);
	};

	pugi::xml_node writeVector(pugi::xml_node parent, const char* name, const Vector3& value)
	{
		auto node = parent.append_child(name);
		node.append_attribute("x") = value.x;
		node.append_attribute("y") = value.y;
		node.append_attribute("z") = value.z;
		return node;
	}

	pugi::xml_node writeQuaternion(pugi::xml_node parent, const char* name, const Quaternion& value)
	{
		auto node = parent.append_child(name);
		node.append_attribute("x") = value.x;
		node.append_attribute("y") = value.y;
		node.append_attribute("z") = value.z;
		node.append_attribute("w") = value.w;
		return node;
	}

	Vector3 readVector(const pugi::xml_node& parent, const char* name)
	{
		const auto node = parent.child(name);
		return {
			node.attribute("x").as_float(),
			node.attribute("y").as_float(),
			node.attribute("z").as_float()
		};
	}

	Quaternion readQuaternion(const pugi::xml_node& parent, const char* name)
	{
		const auto node = parent.child(name);
		return {
			node.attribute("x").as_float(),
			node.attribute("y").as_float(),
			node.attribute("z").as_float(),
			node.attribute("w").as_float()
		};
	}

	std::string timestamp()
	{
		const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
		tm utc{};
		gmtime_s(&utc, &now);
		char value[32]{};
		strftime(value, std::size(value), "%Y-%m-%dT%H:%M:%SZ", &utc);
		return value;
	}

	void collectEntities(const ECS::Scene& scene, ECS::Entity entity, std::vector<ECS::Entity>& entities)
	{
		entities.push_back(entity);
		for (ECS::Entity candidate : scene.Entities())
		{
			const auto* parent = scene.GetComponent<ECS::ParentComponent>(candidate);
			if (parent && parent->parent == entity)
				collectEntities(scene, candidate, entities);
		}
	}

	std::vector<ECS::Entity> rootAssets(const ECS::Scene& scene)
	{
		std::vector<ECS::Entity> roots;
		for (ECS::Entity entity : scene.Entities())
			if (scene.HasComponent<ECS::PlacedAssetComponent>(entity))
				roots.push_back(entity);
		return roots;
	}

	void destroyTree(ECS::Scene& scene, ECS::Entity root)
	{
		std::vector<ECS::Entity> entities;
		collectEntities(scene, root, entities);
		for (auto it = entities.rbegin(); it != entities.rend(); ++it)
			scene.DestroyEntity(*it);
	}

	void writeTransform(pugi::xml_node node, const ObjectTransformation& transform)
	{
		writeVector(node, "Position", transform.position);
		writeQuaternion(node, "Orientation", transform.orientation);
		writeVector(node, "Scale", transform.scale);
	}

	ObjectTransformation readTransform(const pugi::xml_node& node)
	{
		ObjectTransformation transform;
		transform.position = readVector(node, "Position");
		transform.orientation = readQuaternion(node, "Orientation");
		transform.scale = readVector(node, "Scale");
		return transform;
	}

	void restoreAsset(ECS::Scene& scene, EntityRenderManager& entityRenderManager,
		ECS::Entity root, const std::vector<EntityState>& saved)
	{
		std::vector<ECS::Entity> loaded;
		collectEntities(scene, root, loaded);
		if (saved.size() != loaded.size())
		{
			Logger::logWarning(std::format(
				"Scene state asset topology changed: saved {} entities, loaded {}", saved.size(), loaded.size()));
		}

		const size_t count = std::min(saved.size(), loaded.size());
		for (size_t i = 0; i < count; ++i)
		{
			const auto* name = scene.GetComponent<ECS::NameComponent>(loaded[i]);
			if (!name || name->name != saved[i].name)
			{
				Logger::logWarning(std::format(
					"Scene state asset entity mismatch at index {}: expected {}, found {}",
					i, saved[i].name, name ? name->name : "<unnamed>"));
			}

			if (scene.HasComponent<ECS::TransformComponent>(loaded[i]))
				entityRenderManager.initializeTransformation(loaded[i], saved[i].transform);
		}
	}
}

bool SceneState::save(const std::string& path, ApplicationCore& app, const Camera& camera,
	const Environment& environment)
{
	pugi::xml_document document;
	auto root = document.append_child("SceneState");
	root.append_attribute("version") = 1;
	root.append_attribute("timestamp") = timestamp().c_str();

	auto cameraNode = root.append_child("Camera");
	writeVector(cameraNode, "Position", camera.getPosition());
	cameraNode.append_attribute("Yaw") = camera.getYaw();
	cameraNode.append_attribute("Pitch") = camera.getPitch();

	auto environmentNode = root.append_child("Environment");
	environmentNode.append_attribute("timeOfDay") = environment.timeOfDay;
	environmentNode.append_attribute("latitude") = environment.latitude;
	environmentNode.append_attribute("dayOfYear") = environment.dayOfYear;
	environmentNode.append_attribute("moonOrbitAngle") = environment.moonOrbitAngle;
	environmentNode.append_attribute("moonOrbitTilt") = environment.moonOrbitTilt;

	if (const auto entity = app.waterSystem.getEntity(); app.scene.IsAlive(entity))
	{
		const auto* water = app.scene.GetComponent<ECS::WaterComponent>(entity);
		const auto* transform = app.scene.GetComponent<ECS::TransformComponent>(entity);
		if (water && transform)
		{
			auto node = root.append_child("Water");
			writeTransform(node, transform->transformation);
			node.append_attribute("heightTexture") = water->heightTexture.c_str();
			node.append_attribute("minimumHeightOffset") = water->minimumHeightOffset;
			node.append_attribute("maximumHeightOffset") = water->maximumHeightOffset;
			node.append_attribute("updateSimulation") = water->updateSimulation;
			node.append_attribute("updateLod") = water->updateLod;
		}
	}

	for (ECS::Entity assetRoot : rootAssets(app.scene))
	{
		const auto* placedAsset = app.scene.GetComponent<ECS::PlacedAssetComponent>(assetRoot);
		std::vector<ECS::Entity> entities;
		collectEntities(app.scene, assetRoot, entities);

		auto assetNode = root.append_child("PlacedAsset");
		assetNode.append_attribute("path") = placedAsset->path.c_str();

		for (size_t i = 0; i < entities.size(); ++i)
		{
			const auto* name = app.scene.GetComponent<ECS::NameComponent>(entities[i]);
			const auto* transform = app.scene.GetComponent<ECS::TransformComponent>(entities[i]);
			const auto* parent = app.scene.GetComponent<ECS::ParentComponent>(entities[i]);
			if (!name || !transform)
				continue;

			auto entityNode = assetNode.append_child("Entity");
			entityNode.append_attribute("id") = static_cast<unsigned int>(i);
			entityNode.append_attribute("name") = name->name.c_str();
			if (parent && i > 0)
			{
				const auto parentIndex = std::find(entities.begin(), entities.end(), parent->parent) - entities.begin();
				entityNode.append_attribute("parent") = static_cast<unsigned int>(parentIndex);
			}
			writeTransform(entityNode, transform->transformation);
		}
	}

	for (ECS::Entity entity : app.scene.Entities())
	{
		const auto* spawner = app.scene.GetComponent<ECS::WildlifeSpawnerComponent>(entity);
		const auto* transform = app.scene.GetComponent<ECS::TransformComponent>(entity);
		if (!spawner || !transform)
			continue;

		auto node = root.append_child("WildlifeSpawner");
		writeTransform(node, transform->transformation);
		if (const auto* name = app.scene.GetComponent<ECS::NameComponent>(entity))
			node.append_attribute("name") = name->name.c_str();
		node.append_attribute("species") = WildlifeTypeNames[static_cast<size_t>(spawner->type)];
		node.append_attribute("count") = spawner->count;
		node.append_attribute("radius") = spawner->radius;
	}

	const auto parentPath = std::filesystem::path(path).parent_path();
	if (!parentPath.empty())
		std::filesystem::create_directories(parentPath);
	if (!document.save_file(path.c_str()))
	{
		Logger::logError("Failed to save scene state " + path);
		return false;
	}

	Logger::log("Saved scene state " + path);
	return true;
}

bool SceneState::load(const std::string& path, ApplicationCore& app, Camera& camera,
	Environment& environment)
{
	pugi::xml_document document;
	if (const auto result = document.load_file(path.c_str()); !result)
	{
		Logger::logError(std::format("Failed to load scene state {}: {}", path, result.description()));
		return false;
	}

	const auto root = document.child("SceneState");
	if (!root || root.attribute("version").as_uint() > 1)
	{
		Logger::logError("Unsupported scene state format " + path);
		return false;
	}

	for (ECS::Entity assetRoot : rootAssets(app.scene))
		destroyTree(app.scene, assetRoot);

	std::vector<ECS::Entity> oldSpawners;
	for (ECS::Entity entity : app.scene.Entities())
		if (app.scene.HasComponent<ECS::WildlifeSpawnerComponent>(entity))
			oldSpawners.push_back(entity);
	for (ECS::Entity entity : oldSpawners)
		app.scene.DestroyEntity(entity);

	for (const auto& node : root.children("WildlifeSpawner"))
	{
		const std::string_view species = node.attribute("species").as_string();
		const auto found = std::find(std::begin(WildlifeTypeNames), std::end(WildlifeTypeNames), species);
		if (found == std::end(WildlifeTypeNames))
		{
			Logger::logWarning("Scene state has unknown wildlife species " + std::string(species));
			continue;
		}

		const auto type = static_cast<WildlifeType>(found - std::begin(WildlifeTypeNames));
		const auto entity = app.wildlifeSystem.createSpawner(type, readVector(node, "Position"));

		if (auto* spawner = app.scene.GetComponent<ECS::WildlifeSpawnerComponent>(entity))
		{
			spawner->count = node.attribute("count").as_int(spawner->count);
			spawner->radius = node.attribute("radius").as_float(spawner->radius);
		}
		if (auto* name = app.scene.GetComponent<ECS::NameComponent>(entity); name && node.attribute("name"))
			name->name = node.attribute("name").as_string();
	}

	app.renderSystem.core.WaitForAllFrames();
	DirectX::ResourceUploadBatch batch(app.renderSystem.core.device);
	batch.Begin();

	for (const auto& assetNode : root.children("PlacedAsset"))
	{
		std::vector<EntityState> saved;
		for (const auto& entityNode : assetNode.children("Entity"))
		{
			saved.push_back({
				entityNode.attribute("name").as_string(),
				readTransform(entityNode),
				entityNode.attribute("parent").as_ullong(static_cast<unsigned long long>(-1))
			});
		}

		const std::string assetPath = assetNode.attribute("path").as_string();
		auto loaded = AssetLoader::load(assetPath,
			{ batch, app.renderWorld, app.renderSystem, app.resources,
				app.scene, app.entityRenderManager });
		if (!app.scene.IsAlive(loaded.root))
		{
			Logger::logWarning("Scene state could not restore placed asset " + assetPath);
			continue;
		}

		restoreAsset(app.scene, app.entityRenderManager, loaded.root, saved);
	}

	batch.End(app.renderSystem.core.commandQueue).wait();

	bool waterLoaded = true;
	if (const auto node = root.child("Water"))
	{
		const auto entity = app.waterSystem.create(readTransform(node), false);
		if (!app.scene.IsAlive(entity))
			waterLoaded = false;
		else
		{
			const float minimum = node.attribute("minimumHeightOffset").as_float(0.0f);
			const float maximum = node.attribute("maximumHeightOffset").as_float(50.0f);
			if (!app.waterSystem.setHeightRange(minimum, maximum) ||
				!app.waterSystem.setHeightTexture(node.attribute("heightTexture").as_string()))
				waterLoaded = false;
			auto* water = app.scene.GetComponent<ECS::WaterComponent>(entity);
			water->updateSimulation = node.attribute("updateSimulation").as_bool(true);
			water->updateLod = node.attribute("updateLod").as_bool(true);
			app.scene.NotifyComponentChanged<ECS::WaterComponent>(entity);
		}
	}
	else
		app.waterSystem.detach();

	if (const auto environmentNode = root.child("Environment"))
	{
		environment.timeOfDay = environmentNode.attribute("timeOfDay").as_float(environment.timeOfDay);
		environment.latitude = environmentNode.attribute("latitude").as_float(environment.latitude);
		environment.dayOfYear = environmentNode.attribute("dayOfYear").as_int(environment.dayOfYear);
		environment.moonOrbitAngle = environmentNode.attribute("moonOrbitAngle").as_float(environment.moonOrbitAngle);
		environment.moonOrbitTilt = environmentNode.attribute("moonOrbitTilt").as_float(environment.moonOrbitTilt);
		app.updateEnvironment(environment);
	}

	if (const auto cameraNode = root.child("Camera"))
	{
		camera.setPosition(readVector(cameraNode, "Position"));
		camera.setYaw(cameraNode.attribute("Yaw").as_float());
		camera.setPitch(cameraNode.attribute("Pitch").as_float());
	}

	if (!waterLoaded)
	{
		Logger::logError("Scene state loaded, but water could not be fully restored: " + path);
		return false;
	}
	Logger::log("Loaded scene state " + path);
	return true;
}
