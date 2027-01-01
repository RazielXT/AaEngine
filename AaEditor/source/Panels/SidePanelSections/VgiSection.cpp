#include "VgiSection.h"

#include "ApplicationCore.h"
#include "FrameCompositor/Tasks/DeferredVrtComputeTask.h"
#include "FrameCompositor/Tasks/SceneRenderTask.h"
#include "FrameCompositor/Tasks/VoxelizeSceneTask.h"
#include "imgui.h"
#include <algorithm>
#include "Editor/DebugState.h"

void VgiSection::draw(ApplicationCore& app, DebugState& state)
{
	static bool useCS = true;
	if (ImGui::Checkbox("Use CS", &useCS))
		state.compositorDefine = { "VGI_PS", !useCS };

	if (useCS)
	{
		static constexpr UINT rayCountOptions[] = { 2, 4, 8, 16, 32 };
		static const char* rayCountLabels[] = { "2", "4", "8", "16", "32" };
		int currentRayCountIndex = 3;
		const UINT currentRayCount = DeferredVrtComputeTask::getRayCount();
		for (int i = 0; i < std::size(rayCountOptions); i++)
		{
			if (rayCountOptions[i] == currentRayCount)
			{
				currentRayCountIndex = i;
				break;
			}
		}
		if (ImGui::Combo("Ray count", &currentRayCountIndex, rayCountLabels, static_cast<int>(std::size(rayCountLabels))))
		{
			DeferredVrtComputeTask::setRayCount(rayCountOptions[currentRayCountIndex]);
		}
	}

	if (ImGui::Checkbox("Show voxels", &showVoxels))
		SceneRenderTask::Get().showVoxels(showVoxels);

	if (showVoxels)
	{
		if (ImGui::InputInt("Show voxels index", &showVoxelsIndex))
		{
			showVoxelsIndex = std::clamp(showVoxelsIndex, 0, 3);
			app.resources.materials.getMaterial("VisualizeVoxelTexture")->SetParameter("VoxelIndex", &showVoxelsIndex, 1);
		}
		if (ImGui::InputInt("Show voxels MIP", &showVoxelsMip))
		{
			showVoxelsMip = std::clamp(showVoxelsMip, 0, 7);
			app.resources.materials.getMaterial("VisualizeVoxelTexture")->SetParameter("VoxelMip", &showVoxelsMip, 1);
		}
	}

	if (ImGui::Button("Regenerate voxels"))
		VoxelizeSceneTask::Get().revoxelize();
}
