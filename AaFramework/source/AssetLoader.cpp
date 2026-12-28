#include "AssetLoader.h"

#include "ECS/Components.h"
#include "Managers/EntityRenderManager.h"
#include "PrefabLoader.h"
#include "Resources/GraphicsResources.h"
#include "Resources/Model/GltfLoader.h"
#include "Scene/Collection/SceneCollection.h"
#include "SceneParser.h"
#include "Utils/Logger.h"

#include <filesystem>
#include <utility>

namespace
{
	AssetLoader::Result loadGltf(const std::string& path, AssetLoader::Ctx& ctx)
	{
		SceneCollection::LoadCtx loadContext = {
			ctx.batch, ctx.renderWorld, ctx.renderSystem, ctx.resources, ctx.placement
		};
		const auto resource = GltfLoader::load(path, loadContext);

		AssetLoader::Result result;
		const bool compound = resource.entities.size() > 1;
		if (compound)
		{
			result.root = ctx.entityRenderManager.create(
				std::filesystem::path(path).stem().string(), ctx.placement);
		}

		for (const auto& source : resource.entities)
		{
			auto material = ctx.resources.materials.getMaterial(source.materialName, ctx.batch);
			if (!material)
			{
				Logger::logWarning("Failed to load glTF material " + source.materialName);
				continue;
			}
			auto model = ctx.resources.models.getModel(source.mesh.name, ctx.batch, { resource.path });
			if (!model)
			{
				Logger::logWarning("Failed to load glTF mesh " + source.mesh.name);
				continue;
			}

			ECS::RenderComponent render;
			render.model = model;
			render.material = material;
			render.properties.order = material->IsTransparent() ? Order::Transparent : Order::Normal;

			auto entity = ctx.entityRenderManager.create(
				source.name.empty() ? source.mesh.name : source.name,
				source.tr, render, result.root);
			result.entities.push_back(entity);
			if (!ctx.scene.IsAlive(result.root))
				result.root = entity;
		}

		return result;
	}
}

AssetLoader::Result AssetLoader::load(const std::string& path, Ctx ctx)
{
	Result result;

	if (path.ends_with(".gltf") || path.ends_with(".glb"))
		result = loadGltf(path, ctx);
	else if (path.ends_with(".scene"))
	{
		auto scene = SceneParser::load(path,
			{ ctx.batch, ctx.renderWorld, ctx.renderSystem, ctx.resources,
				ctx.scene, ctx.entityRenderManager, ctx.placement });
		result.root = scene.root;
	}
	else if (path.ends_with(".prefab"))
	{
		result.entities = PrefabLoader::load(path,
			{ ctx.batch, ctx.resources, ctx.scene, ctx.entityRenderManager, ctx.placement });
		if (result.entities.size() > 1)
		{
			auto* parent = ctx.scene.GetComponent<ECS::ParentComponent>(result.entities.front());
			result.root = parent ? parent->parent : result.entities.front();
		}
		else if (!result.entities.empty())
			result.root = result.entities.front();
	}
	else
	{
		Logger::logWarning("Unsupported asset format: " + path);
		return result;
	}

	if (ctx.scene.IsAlive(result.root))
		ctx.scene.AddComponent(result.root, ECS::PlacedAssetComponent{ path });

	return result;
}
