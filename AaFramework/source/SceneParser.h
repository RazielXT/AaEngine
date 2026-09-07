#pragma once

#include "Scene/RenderWorld.h"
#include "Physics/PhysicsManager.h"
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
		PhysicsManager& physicsMgr;
		EntityRenderManager& entityRenderManager;
		ObjectTransformation placement = {};
	};

	struct Result
	{
		std::map<MaterialInstance*, InstanceGroupDescription> instanceDescriptions;
	};

	Result load(std::filesystem::path, Ctx ctx);
}
