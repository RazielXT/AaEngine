#pragma once

#include "RenderCore/RenderSystem.h"
#include "RenderCore/ShadowMaps.h"
#include "Scene/RenderWorld.h"
#include "Scene/EntityInstancing.h"
#include "RenderObject/DrawPrimitives.h"
#include "FrameCompositor/FrameCompositor.h"
#include "Resources/GraphicsResources.h"
#include "Physics/PhysicsManager.h"
#include "Physics/TerrainPhysics.h"
#include "Physics/VegetationPhysics.h"
#include "Physics/WaterSimInteractionUpdater.h"
#include "RenderObject/Sky/SkyRendering.h"
#include "RenderObject/Grass/Grass.h"
#include "RenderObject/Terrain/ProgressiveTerrain.h"
#include "RenderObject/Vegetation/Vegetation.h"
#include "RenderObject/WaterSim/WaterSim.h"
#include "ECS/Scene.h"
#include "Managers/EntityRenderManager.h"
#include "Managers/PhysicsSystem.h"
#include "Managers/AnimationSystem.h"
#include "Managers/RenderFacilitySystems.h"
#include "Managers/WaterSystem.h"
#include "Wildlife/WildlifeSystem.h"
#include "SceneState.h"

#include <memory>
#include <vector>
#include "Utils/InitWorkingDirectory.h"

class SplineConstruction;

namespace DirectX
{
	class ResourceUploadBatch;
}

struct DebugReporter
{
	DebugReporter();
	~DebugReporter();
};

class ApplicationCore : public ViewportListener
{
	DebugReporter reporter; //initialized first

public:

	ApplicationCore(TargetViewport& viewport);
	~ApplicationCore();

	struct InitParams
	{
		FrameCompositor::InitConfig compositor;
	};
	void initialize(const TargetWindow& window, const InitParams& appParams = InitParams{});

	void beginRendering(std::function<bool(float)>);
	void renderFrame(Camera& camera, const std::function<void()>& afterWildlifeUpdate = {});
	HRESULT present();

	void loadScene();
	void updateEnvironment(const SceneState::Environment& environment);

	InitWorkingDirectory init;

	RenderSystem renderSystem;
	GraphicsResources resources;
	RenderWorld renderWorld;
	RenderServices renderServices;
	InstancingManager instancing;
	ProgressiveTerrain terrain;
	Vegetation vegetation;
	Grass grass;
	WaterSim water;
	PhysicsManager physicsMgr;
	ECS::Scene scene;
	EntityRenderManager entityRenderManager;
	PhysicsSystem physicsSystem;
	AnimationSystem animationSystem;
	TerrainSystem terrainSystem;
	VegetationSystem vegetationSystem;
	GrassSystem grassSystem;
	InstancingSystem instancingSystem;
	WaterSystem waterSystem;
	WildlifeSystem wildlifeSystem;
	FrameParameters params;
	TerrainPhysics terrainPhysics;
	VegetationPhysics vegetationPhysics;
	WaterSimInteractionUpdater waterInteraction;
	FrameCompositor* compositor;
	ShadowMaps* shadowMap;
	SceneLights lights;

	PlanesModel planes;
	SkyRendering sky;
private:
	void initializeSplineConstructionPreview(DirectX::ResourceUploadBatch& batch);

	std::vector<std::unique_ptr<SplineConstruction>> splineConstructionPreviews;

	void onViewportResize(UINT, UINT) override;
	void onScreenResize(UINT, UINT) override;
	float timeSinceLastFrame{};
};
