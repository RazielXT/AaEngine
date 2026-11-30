#pragma once

#include "ECS/Scene.h"
#include "Scene/RenderObject.h"

#include <string>
#include <vector>

class EntityRenderManager;
class RenderSystem;
class RenderWorld;
struct GraphicsResources;

namespace DirectX
{
	class ResourceUploadBatch;
}

namespace AssetLoader
{
	struct Ctx
	{
		DirectX::ResourceUploadBatch& batch;
		RenderWorld& renderWorld;
		RenderSystem& renderSystem;
		GraphicsResources& resources;
		ECS::Scene& scene;
		EntityRenderManager& entityRenderManager;
		ObjectTransformation placement = {};
	};

	struct Result
	{
		ECS::Entity root;
		std::vector<ECS::Entity> entities;
	};

	Result load(const std::string& path, Ctx ctx);
}
