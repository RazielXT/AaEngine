#pragma once

#include "SidePanelSections/SkySection.h"
#include "SidePanelSections/SplineRoadSection.h"
#include "SidePanelSections/TextureOverlaySection.h"
#include "SidePanelSections/VgiSection.h"
#include "ECS/Components.h"
#include "SceneState.h"

#include <memory>

class ApplicationCore;
class EditorSelection;
class SceneTreePanel;
class SplineRoadTool;
class ViewportPanel;
class Camera;
struct DebugState;
struct ObjectTransformation;

class SidePanel
{
public:

	SidePanel(ApplicationCore& app, EditorSelection& selection, DebugState& state, SceneTreePanel& sceneTree, ViewportPanel& viewportPanel);
	~SidePanel();

	void draw(Camera& camera);
	void updateCamera(Camera& camera);

private:

	void drawScenePanel(Camera& camera);
	void drawWorldPanel(Camera& camera);
	void drawRenderingPanel();

	void drawAddComponent(ECS::Entity entity);

	ApplicationCore& app;
	EditorSelection& selection;
	DebugState& state;
	SceneTreePanel& sceneTree;
	ViewportPanel& viewportPanel;

	TextureOverlaySection textureOverlaySection;
	VgiSection vgiSection;
	SkySection skySection;
	SplineRoadSection splineRoadSection;
	SceneState::Environment sceneEnvironment;
	std::unique_ptr<SplineRoadTool> splineRoadTool;

	bool cameraFollow = false;
	bool cameraFollowHeading = false;
	float cameraFollowDistance = 2.0f;
	Vector3 cameraFollowOffset{ 0, 1, 0 };
	Vector3 cameraFollowPreviousPosition{};
	Vector3 cameraFollowHeadingDirection{ 0, 0, 1 };
	ECS::Entity cameraFollowEntity{};
};
