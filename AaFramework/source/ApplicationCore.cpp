#include "ApplicationCore.h"
#include "Utils/Logger.h"
#include "App/Directories.h"
#include "SceneParser.h"
#include "Resources/Model/ModelResources.h"
#include "Resources/Shader/ShaderLibrary.h"
#include "Resources/Material/MaterialResources.h"
#include "RenderCore/TextureData.h"
#include "FrameCompositor/FrameCompositor.h"
#include "FrameCompositor/Tasks/VoxelizeSceneTask.h"
#include "RenderObject/Terrain/TerrainGridParams.h"
#include "Physics/Render/PhysicsRenderTask.h"
#include "Objects/SplineConstruction.h"
#include <dxgidebug.h>
#include <algorithm>
#include <filesystem>

ApplicationCore::ApplicationCore(TargetViewport& viewport)
	: renderSystem(viewport), resources(renderSystem), renderWorld(resources), entityRenderManager(scene, renderWorld),
	physicsSystem(scene, physicsMgr),
	animationSystem(scene, entityRenderManager, *renderSystem.core.device),
	terrainSystem(scene, entityRenderManager, renderWorld, renderServices, terrain),
	vegetationSystem(scene, entityRenderManager, renderWorld, renderServices, vegetation),
	grassSystem(scene, entityRenderManager, renderWorld, renderServices, grass),
	instancingSystem(scene, entityRenderManager, renderWorld, renderServices, instancing),
	waterSystem(scene, entityRenderManager, renderWorld, renderServices, water)
{
	renderServices.provide(sky);
	renderWorld.provideObjects(ObjectType::Instanced, instancing);
	viewport.listeners.push_back(this);
	Vector3(-1, -1, -1).Normalize(lights.directionalLight.direction);
}

ApplicationCore::~ApplicationCore()
{
	renderSystem.core.WaitForAllFrames();
	scene.Clear();
	renderWorld.update();
	renderWorld.removeObjects(ObjectType::Instanced, instancing);

	delete compositor;
	delete shadowMap;
}

void ApplicationCore::initialize(const TargetWindow& window, const InitParams& appParams)
{
	if (!std::filesystem::exists(DATA_DIRECTORY) || !std::filesystem::is_directory(DATA_DIRECTORY))
		Logger::logError("Missing directory " + std::filesystem::absolute(DATA_DIRECTORY).string());

	resources.shaderDefines.setDefine("CFG_SHADOW_HIGH", true);

	ColorSpace colorSpace{};
	if (renderSystem.core.IsDisplayHDR())
		colorSpace = { .outputFormat = DXGI_FORMAT_R10G10B10A2_UNORM, .type = ColorSpace::HDR10 };
	renderSystem.core.initializeSwapChain(window, colorSpace);

	shadowMap = new ShadowMaps(renderSystem, lights.directionalLight, params.sky);
	shadowMap->init();

	{
		ResourceUploadBatch batch(renderSystem.core.device);
		batch.Begin();

		sky.initializeSkyParameters(params.sky, renderSystem.core.device, resources, batch);
		vegetation.initialize(renderSystem, resources, batch);
		grass.initialize(renderSystem, resources, batch);

		auto uploadResourcesFinished = batch.End(renderSystem.core.commandQueue);
		uploadResourcesFinished.wait();
	}

	compositor = new FrameCompositor(appParams.compositor, { params, renderSystem, resources, renderServices }, renderWorld, *shadowMap);
	compositor->setColorSpace(colorSpace);
	compositor->registerTask("RenderPhysics", [this](RenderProvider& provider, RenderWorld& renderWorld)
	{
		return std::make_shared<PhysicsRenderTask>(provider, renderWorld, physicsMgr);
	});
	compositor->reloadPasses();

	instancing.initialize(renderSystem, resources);

	physicsMgr.init();
	terrainPhysics.init(renderSystem.core.device);

	Logger::log("ApplicationCore Initialized");
}

void ApplicationCore::beginRendering(std::function<bool(float)> onUpdate)
{
	LARGE_INTEGER freq;
	QueryPerformanceFrequency(&freq);
	auto frequency = (float)freq.QuadPart;
	LARGE_INTEGER lastTime{};
	QueryPerformanceCounter(&lastTime);

	MSG msg{};
	while (msg.message != WM_QUIT)
	{
		if (PeekMessage(&msg, 0, 0, 0, PM_REMOVE))
		{
			TranslateMessage(&msg);
			DispatchMessage(&msg);
		}
		else
		{
			// Update time
			LARGE_INTEGER thisTime;
			QueryPerformanceCounter(&thisTime);
			timeSinceLastFrame = (thisTime.QuadPart - lastTime.QuadPart) / frequency;
			lastTime = thisTime;

			if (timeSinceLastFrame > 0.1f)
				timeSinceLastFrame = 0.1f;

			if (!onUpdate(timeSinceLastFrame))
				return;
		}
	}
}

void ApplicationCore::renderFrame(Camera& camera)
{
	params.time += timeSinceLastFrame;
	params.timeDelta = timeSinceLastFrame;
	params.frameIndex = renderSystem.core.frameIndex;
	params.frameCounter++;

	terrainPhysics.consumeReadbacks(camera.getPosition(), terrain.params, physicsMgr);
	waterInteraction.update(timeSinceLastFrame, physicsMgr, water);

	animationSystem.update(timeSinceLastFrame, renderSystem.core.frameIndex);
	renderWorld.update();
	instancing.update();
	camera.updateMatrix();
	shadowMap->update(renderSystem.core.frameIndex, camera);

	sky.updateSkyParameters(params.sky, renderSystem.core.frameIndex);

	RenderContext ctx = { &camera };
	compositor->render(ctx);
}

HRESULT ApplicationCore::present()
{
	HRESULT r = renderSystem.core.Present();
	renderSystem.core.EndFrame();

	return r;
}

void ApplicationCore::onViewportResize(UINT, UINT)
{
	compositor->reloadTextures();
}

void ApplicationCore::onScreenResize(UINT, UINT)
{
}

void ApplicationCore::updateEnvironment(const SceneState::Environment& environment)
{
	const float declination = XMConvertToRadians(-23.44f)
		* std::cos(XM_2PI / 365.0f * (environment.dayOfYear + 10));
	const float hourAngle = (environment.timeOfDay - 12.0f) * (XM_PI / 12.0f);
	const float latitude = environment.latitude;

	const float sinAltitude = std::sin(latitude) * std::sin(declination)
		+ std::cos(latitude) * std::cos(declination) * std::cos(hourAngle);
	const float altitude = std::asin(std::clamp(sinAltitude, -1.0f, 1.0f));
	const float cosAzimuth = (std::sin(declination) - std::sin(altitude) * std::sin(latitude))
		/ (std::cos(altitude) * std::cos(latitude));
	float azimuth = std::acos(std::clamp(cosAzimuth, -1.0f, 1.0f));
	if (hourAngle > 0)
		azimuth = XM_2PI - azimuth;

	const Vector3 sunPosition(
		std::cos(altitude) * std::sin(azimuth),
		std::sin(altitude),
		std::cos(altitude) * std::cos(azimuth));
	lights.directionalLight.direction = -sunPosition;
	lights.directionalLight.direction.Normalize();

	const float moonHourAngle = hourAngle + XMConvertToRadians(environment.moonOrbitAngle);
	const float moonDeclination = declination + XMConvertToRadians(environment.moonOrbitTilt);
	const float sinMoonAltitude = std::sin(latitude) * std::sin(moonDeclination)
		+ std::cos(latitude) * std::cos(moonDeclination) * std::cos(moonHourAngle);
	const float moonAltitude = std::asin(std::clamp(sinMoonAltitude, -1.0f, 1.0f));
	const float cosMoonAzimuth = (std::sin(moonDeclination)
		- std::sin(moonAltitude) * std::sin(latitude))
		/ (std::cos(moonAltitude) * std::cos(latitude));
	float moonAzimuth = std::acos(std::clamp(cosMoonAzimuth, -1.0f, 1.0f));
	if (std::sin(moonHourAngle) > 0)
		moonAzimuth = XM_2PI - moonAzimuth;

	params.sky.MoonDirection = Vector3(
		std::cos(moonAltitude) * std::sin(moonAzimuth),
		std::sin(moonAltitude),
		std::cos(moonAltitude) * std::cos(moonAzimuth));

	const float eclipseFactor = smoothstep(
		0.9995f, 0.99995f, params.sky.MoonDirection.Dot(-params.sky.SunDirection));
	params.sky.EclipseFactor = std::lerp(1.0f, 0.05f, eclipseFactor);
}

void ApplicationCore::loadScene()
{
	renderSystem.core.WaitForAllFrames();
	scene.Clear();
	renderWorld.update();
	renderWorld.clear();
	instancing.clear();
	vegetation.clear();
	grass.clear();
	terrainPhysics.clear(physicsMgr);
	physicsMgr.init();
	terrainPhysics.init(renderSystem.core.device);
	resources.models.clear();

	ResourceUploadBatch batch(renderSystem.core.device);
	batch.Begin();

	sky.createSky(renderWorld, resources.materials, batch);
	sky.createClouds(renderWorld, resources.materials, renderSystem.core.device, batch);
	sky.createMoon(renderWorld, resources.materials, batch);

	auto commands = renderSystem.core.CreateCommandList(L"loadScene", PixColor::Load);
	{
		auto marker = renderSystem.core.StartCommandList(commands);

		//initialize gpu resources
		{
			shadowMap->clear(commands.commandList);
		}

		marker.move("loadSceneVoxels", commands.color);
		VoxelizeSceneTask::Get().clear(commands.commandList);

 		marker.move("loadSceneTerrain", commands.color);
		water.initializeGpuResources(renderSystem, resources, batch);
		terrain.initialize(renderSystem, resources, batch, renderWorld);

		ECS::Entity environment = entityRenderManager.create("Environment", {});
		instancingSystem.attach("Instancing", environment);

		auto sphereModel = resources.models.getCoreModel("sphere.mesh");
		auto sphereMaterial = resources.materials.getMaterial("ConcreteSphereInstanced", batch);
		HeightmapInstanceGroupDescription sphereGroup;
		sphereGroup.material = sphereMaterial;
		sphereGroup.model = sphereModel;
		sphereGroup.sectorCount = { 8, 8 };
		sphereGroup.sectorWorldSize = terrain.params.tileSize / 4;
		sphereGroup.maxInstancesPerSector = 256;
		sphereGroup.instanceBounds = sphereModel->bbox;

		SlopePlacementParams spherePlacement;
		spherePlacement.samplesPerAxis = 16;
		spherePlacement.density = 0.08f;
		spherePlacement.minNormalY = 0.85f;
		spherePlacement.minScale = 2.0f;
		spherePlacement.maxScale = 4.0f;
		spherePlacement.heightOffset = sphereModel->bbox.Extents.y * spherePlacement.maxScale;
		sphereGroup.instanceBounds.Extents.x *= spherePlacement.maxScale;
		sphereGroup.instanceBounds.Extents.y *= spherePlacement.maxScale;
		sphereGroup.instanceBounds.Extents.z *= spherePlacement.maxScale;
		sphereGroup.placement = CreateSlopePlacementShader(spherePlacement);
		instancingSystem.buildHeightmap("Terrain spheres", sphereGroup, terrain);

		InstanceGroupDescription cpuSphereGroup;
		cpuSphereGroup.material = sphereMaterial;
		cpuSphereGroup.model = sphereModel;
		cpuSphereGroup.sectorWorldSize = 16.0f;
		for (UINT row = 0; row < 2; row++)
		{
			for (UINT column = 0; column < 3; column++)
			{
				ObjectTransformation transformation;
				transformation.position = { -6.0f + column * 6.0f, 8.0f, -12.0f + row * 6.0f };
				transformation.scale = Vector3(1.0f + column * 0.5f);
				cpuSphereGroup.objects.push_back(transformation);
			}
		}
		instancingSystem.build("CPU spheres", cpuSphereGroup);

		vegetation.createChunks(renderWorld, renderSystem, resources, batch, terrain);
		grass.createChunks(renderWorld, renderSystem, resources, batch, terrain);
		water.initializeTarget(terrain.getHeightmap({ 0,0 }), renderWorld, { terrain.params.tileSize, terrain.params.tileSize }, terrain.getHeightmapPosition({ 0,0 }));

		terrainSystem.attach("Terrain", environment);
		vegetationSystem.attach("Vegetation", environment);
		grassSystem.attach("Grass", environment);
		waterSystem.attach("Water", environment);
		initializeSplineConstructionPreview(batch);
	}
	terrain.postUpdateCallback = [this](ID3D12GraphicsCommandList* commandList, ProgressiveTerrain& terrain)
	{
		terrainPhysics.requestReadbacks(commandList, terrain);
	};

	auto uploadResourcesFinished = batch.End(renderSystem.core.commandQueue);
	uploadResourcesFinished.wait();

	renderSystem.core.ExecuteCommandList(commands);
	renderSystem.core.WaitForCurrentFrame();
	commands.deinit();

}

void ApplicationCore::initializeSplineConstructionPreview(DirectX::ResourceUploadBatch& batch)
{
	splineConstructionPreviews.clear();

	auto addPreview = [this, &batch](ShapeProfile2D profile, const std::vector<SplinePoint>& points, Vector3 color, bool physics = true)
	{
		auto construction = std::make_unique<SplineConstruction>();
		construction->spline.setTessellationSegments(8);
		construction->spline.setAdaptiveTessellation(6.0f, 24);
		for (const SplinePoint& point : points)
		{
			construction->spline.addPoint(point.position, point.roll);
			construction->spline.setPoint(construction->spline.getPointCount() - 1, point);
		}

		construction->profile = std::move(profile);
		construction->sweepSettings.pathUvScale = 0.25f;
		construction->sweepSettings.profileUvScale = 0.25f;

		SplineConstructionCreateParams params;
		params.materialName = "General";
		params.createMeshPhysics = physics;
		construction->regenerate(renderSystem, resources, renderWorld, &physicsMgr, batch, params);

		color *= 0.8f;

		if (construction->entity)
			construction->entity->Material().setParam("MaterialColor", color * color);

		splineConstructionPreviews.push_back(std::move(construction));
	};

	addPreview(ShapeProfile2D::createRoad(5.0f),
	{
		{ { -44.0f, 6.0f, -24.0f }, 0.0f },
		{ { -28.0f, 6.5f, -12.0f }, 0.15f },
		{ { -16.0f, 6.0f, 6.0f }, -0.2f },
		{ { -4.0f, 7.0f, 20.0f }, 0.25f },
	}, { 0.35f, 0.35f, 0.35f });

	addPreview(ShapeProfile2D::createRectangle(4.0f, 1.0f),
	{
		{ { -38.0f, 11.0f, 26.0f }, 0.0f },
		{ { -22.0f, 12.0f, 34.0f }, 0.35f },
		{ { -6.0f, 12.0f, 30.0f }, -0.25f },
	}, { 0.8f, 0.55f, 0.25f });

	addPreview(ShapeProfile2D::createCircle(2.0f, 32),
	{
		{ { 4.0f, 9.0f, -26.0f }, 0.0f },
		{ { 16.0f, 11.0f, -16.0f }, 0.4f },
		{ { 28.0f, 9.0f, -26.0f }, -0.35f },
	}, { 0.7f, 0.8f, 0.95f });

	addPreview(ShapeProfile2D::createTube(3.0f, 2.35f, 32),
	{
		{ { 2.0f, 10.0f, 8.0f }, 0.0f },
		{ { 16.0f, 13.0f, 20.0f }, 0.45f },
		{ { 32.0f, 10.0f, 10.0f }, -0.35f },
		{ { 44.0f, 12.0f, 26.0f }, 0.7f },
	}, { 0.55f, 0.75f, 1.0f });

	addPreview(ShapeProfile2D::createArc(3.0f, 3.14159265f, 24),
	{
		{ { -8.0f, 14.0f, -38.0f }, 0.0f },
		{ { 10.0f, 17.0f, -44.0f }, 0.5f },
		{ { 30.0f, 15.0f, -38.0f }, -0.45f },
	}, { 0.65f, 0.9f, 0.55f });

	addPreview(ShapeProfile2D::createFilledArc(3.0f, 3.14159265f, 24),
	{
		{ { -8.0f, 20.0f, -54.0f }, 0.0f },
		{ { 10.0f, 22.0f, -60.0f }, -0.35f },
		{ { 30.0f, 20.0f, -54.0f }, 0.4f },
	}, { 0.9f, 0.85f, 0.45f });

	addPreview(ShapeProfile2D::createTube(3.5f, 2.75f, 40),
	{
		{ { -62.0f, 14.0f, -8.0f }, 0.0f },
		{ { -48.0f, 28.0f, 14.0f }, 1.1f },
		{ { -34.0f, 46.0f, -4.0f }, 2.5f },
		{ { -20.0f, 28.0f, -22.0f }, 4.2f },
		{ { -6.0f, 12.0f, 0.0f }, 6.0f },
		{ { 18.0f, 20.0f, 18.0f }, 6.7f },
		{ { 44.0f, 16.0f, -4.0f }, 7.4f },
	}, { 0.95f, 0.45f, 0.65f });
}

DebugReporter::DebugReporter()
{
#ifndef NDEBUG
	ComPtr<ID3D12Debug> debugController;
	if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debugController))))
	{
		debugController->EnableDebugLayer();
	}
#endif
}

DebugReporter::~DebugReporter()
{
#ifndef NDEBUG
	ComPtr<IDXGIDebug> dxgiDebug;
	if (SUCCEEDED(DXGIGetDebugInterface1(0, IID_PPV_ARGS(&dxgiDebug))))
	{
		dxgiDebug->ReportLiveObjects(DXGI_DEBUG_ALL, DXGI_DEBUG_RLO_ALL);
	}
#endif
}
