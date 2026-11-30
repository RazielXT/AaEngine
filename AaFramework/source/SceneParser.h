#pragma once

#include "Scene/RenderWorld.h"
#include "Scene/EntityInstancing.h"
#include "ECS/Scene.h"
#include <filesystem>

class EntityRenderManager;

namespace SceneParser
{
	struct Ctx
	{
		ResourceUploadBatch& batch;
		RenderWorld& renderWorld;
		RenderSystem& renderSystem;
		GraphicsResources& resources;
		ECS::Scene& scene;
		EntityRenderManager& entityRenderManager;
		ObjectTransformation placement = {};
	};

	struct Result
	{
		std::map<MaterialInstance*, InstanceGroupDescription> instanceDescriptions;
		ECS::Entity root;
	};

	Result load(std::filesystem::path, Ctx ctx);
}
