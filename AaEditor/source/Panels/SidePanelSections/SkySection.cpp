#include "SkySection.h"

#include "ApplicationCore.h"
#include "FrameCompositor/Tasks/VoxelizeSceneTask.h"
#include "imgui.h"

void SkySection::draw(ApplicationCore& app, SceneState::Environment& environment)
{
	bool change = ImGui::SliderFloat("Time of Day", &environment.timeOfDay, 0.0f, 24.0f);
	change |= ImGui::SliderFloat("Latitude", &environment.latitude, -XM_PIDIV2, XM_PIDIV2);
	change |= ImGui::SliderInt("Day of Year", &environment.dayOfYear, 1, 365);
	change |= ImGui::SliderFloat("Moon Orbit Angle", &environment.moonOrbitAngle, 0.0f, 360.0f);
	change |= ImGui::SliderFloat("Moon Orbit Tilt", &environment.moonOrbitTilt, -10.0f, 10.0f);

	if (change)
	{
		app.updateEnvironment(environment);
		VoxelizeSceneTask::Get().revoxelize();
	}

	if (ImGui::ColorEdit3("Sun Color", &app.lights.directionalLight.color.x))
	{
		VoxelizeSceneTask::Get().revoxelize();
	}

	ImGui::SliderFloat("Clouds amount", &app.params.sky.CloudsAmount, -1, 1);
	ImGui::SliderFloat("Clouds density", &app.params.sky.CloudsDensity, 0, 1);
	ImGui::SliderFloat("Clouds speed", &app.params.sky.CloudsSpeed, 0, 0.02f);
}
