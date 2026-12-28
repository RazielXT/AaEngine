#include "PrefabLoader.h"
#include "ECS/Components.h"
#include "Managers/EntityRenderManager.h"
#include "Resources/GraphicsResources.h"
#include "Utils/ConfigParser.h"
#include "Utils/Logger.h"
#include <filesystem>
#include <format>

std::vector<ECS::Entity> PrefabLoader::load(const std::string& path, Ctx ctx)
{
	std::vector<ECS::Entity> entities;

	for (auto& obj : Config::Parse(path))
	{
		ObjectTransformation transformation = ctx.placement;
		ECS::RenderComponent render;
		std::string startAnimation;

		for (auto& param : obj.children)
		{
			if (param.type == "scale")
			{
				if (param.params.empty())
					transformation.scale = Vector3(std::stof(param.value));
				else if (param.params.size() == 2)
					transformation.scale = Vector3(std::stof(param.value), std::stof(param.params[0]), std::stof(param.params[1]));
			}
			else if (param.type == "yaw")
			{
				auto radians = XMConvertToRadians(std::stof(param.value));
				transformation.orientation *= Quaternion::CreateFromYawPitchRoll(radians, 0, 0);
			}
			else if (param.type == "pitch")
			{
				auto radians = XMConvertToRadians(std::stof(param.value));
				transformation.orientation *= Quaternion::CreateFromYawPitchRoll(0, radians, 0);
			}
			else if (param.type == "roll")
			{
				auto radians = XMConvertToRadians(std::stof(param.value));
				transformation.orientation *= Quaternion::CreateFromYawPitchRoll(0, 0, radians);
			}
			else if (param.type == "material")
				render.material = ctx.resources.materials.getMaterial(param.value, ctx.batch);
			else if (param.type == "model")
				render.model = ctx.resources.models.getModel(param.value, ctx.batch);
			else if (param.type == "startAnimation")
				startAnimation = param.value;
		}

		if (obj.value.empty() || !render.material || !render.model)
		{
			Logger::logWarning(std::format("Failed to load prefab {} {}", path, obj.value));
			continue;
		}

		auto entity = ctx.entityRenderManager.create(obj.value, transformation, render);

		if (!startAnimation.empty())
		{
			const auto& skinning = render.model->skinning;
			if (skinning && skinning->skeleton->findClip(startAnimation))
				ctx.scene.AddComponent(entity, ECS::AnimationComponent{ startAnimation, true });
			else
				Logger::logWarning(std::format("Prefab {} object {} has no animation {}", path, obj.value, startAnimation));
		}

		entities.push_back(entity);
	}

	if (entities.size() > 1)
	{
		auto group = ctx.entityRenderManager.create(std::filesystem::path(path).stem().string(), ctx.placement);
		for (auto entity : entities)
			ctx.scene.AddComponent(entity, ECS::ParentComponent{ group });
	}

	return entities;
}
