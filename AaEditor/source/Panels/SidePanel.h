#pragma once

#include "SidePanelSections/SkySection.h"
#include "SidePanelSections/SplineRoadSection.h"
#include "SidePanelSections/TextureOverlaySection.h"
#include "SidePanelSections/VgiSection.h"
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

private:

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
};
