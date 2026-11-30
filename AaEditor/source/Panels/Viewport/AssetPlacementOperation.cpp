#include "AssetPlacementOperation.h"

#include "ApplicationCore.h"
#include "AssetLoader.h"
#include "FrameCompositor/Tasks/VoxelizeSceneTask.h"
#include "Scene/Camera.h"

#include <ResourceUploadBatch.h>

namespace
{
	void placeAsset(ApplicationCore& app, const std::string& assetPath, const EntityPicker::PickInfo& pickInfo, Camera& camera)
	{
		ObjectTransformation transform;
		if (pickInfo.id)
		{
			transform.position = pickInfo.position;
			transform.position.y += 2.0f;
		}
		else
		{
			transform.position = camera.getPosition() + camera.getCameraDirection() * 50.0f;
		}

		ResourceUploadBatch batch(app.renderSystem.core.device);
		batch.Begin();

		AssetLoader::load(assetPath,
			{ batch, app.renderWorld, app.renderSystem, app.resources, app.scene, app.entityRenderManager, transform });

		batch.End(app.renderSystem.core.commandQueue).wait();
		VoxelizeSceneTask::Get().revoxelize();
	}
}

ViewportPlacementRequest createAssetPlacementRequest(ApplicationCore& app, std::string assetPath)
{
	ViewportPlacementRequest request;
	request.hint = "Place asset";
	request.place = [&app, assetPath = std::move(assetPath)](const EntityPicker::PickInfo& pickInfo, Camera& camera)
	{
		placeAsset(app, assetPath, pickInfo, camera);
	};
	return request;
}