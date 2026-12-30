#include "ApplicationCore.h"
#include "Utils/Logger.h"
#include "App/Directories.h"
#include "SceneParser.h"
#include "Resources/Model/ModelResources.h"
#include "Resources/Model/GltfLoader.h"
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
#include <stdexcept>

ApplicationCore::ApplicationCore(TargetViewport& viewport)
	: renderSystem(viewport), resources(renderSystem), renderWorld(resources), entityRenderManager(scene, renderWorld),
	physicsSystem(scene, physicsMgr),
	animationSystem(scene, entityRenderManager, *renderSystem.core.device),
	terrainSystem(scene, entityRenderManager, renderWorld, renderServices, terrain),
	vegetationSystem(scene, entityRenderManager, renderWorld, renderServices, vegetation),
	grassSystem(scene, entityRenderManager, renderWorld, renderServices, grass),
	instancingSystem(scene, entityRenderManager, renderWorld, renderServices, instancing),
	waterSystem(scene, entityRenderManager, renderWorld, renderServices, water, renderSystem, resources, terrain),
	wildlifeSystem(scene, entityRenderManager, animationSystem, physicsMgr, waterSystem)
{
	renderServices.provide(sky);
	renderServices.provide(water);
	renderWorld.provideObjects(ObjectType::Instanced, instancing);
	viewport.listeners.push_back(this);
	Vector3(-1, -1, -1).Normalize(lights.directionalLight.direction);
}

ApplicationCore::~ApplicationCore()
{
	renderSystem.core.WaitForAllFrames();
	vegetationPhysics.clear(physicsMgr);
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
	vegetationPhysics.initialize(*renderSystem.core.device, resources.shaders, resources.shaderBuffers);
	vegetation.postUpdateCallback = [this](ID3D12GraphicsCommandList* cmd, const Vegetation::PlacementBuffers& placement)
	{
		vegetationPhysics.recordQuery(cmd, placement);
	};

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

	waterSystem.update(camera.getPosition());
	terrainPhysics.consumeReadbacks(camera.getPosition(), terrain.params, physicsMgr);
	vegetationPhysics.beginFrame(camera.getPosition(), timeSinceLastFrame,
		renderServices.get<Vegetation>() && renderServices.get<ProgressiveTerrain>(), physicsMgr);
	waterInteraction.update(timeSinceLastFrame, physicsMgr, water);
	wildlifeSystem.update(timeSinceLastFrame, camera.getPosition());
	{ // TEMP-DEBUG
		static ECS::Entity followed{};
#pragma warning(suppress : 4996)
		static const char* want = std::getenv("WL_DEBUG");
		if (want)
		{
			for (auto e : scene.Entities())
				if (auto* s = scene.GetComponent<ECS::WildlifeSystemComponent>(e))
					s->settings.bird.spookDistance = 0;
			const std::string mode = want;
			if (!scene.IsAlive(followed))
				for (auto e : scene.Entities())
				{
					auto* n = scene.GetComponent<ECS::NameComponent>(e);
					auto* a = scene.GetComponent<ECS::AnimationComponent>(e);
					if (n && ((mode == "Butterfly" && n->name == "Butterfly")
						|| (mode == "Ground" && n->name == "Bird" && a && !a->clip.starts_with("flight") && a->clip != "takeoff" && a->clip != "landing")
						|| (mode == "Flying" && n->name == "Bird" && a && a->clip.starts_with("flight"))))
					{ followed = e; break; }
				}
			auto grounded = [](const std::string& c) { return !c.starts_with("flight") && c != "takeoff" && c != "landing"; };
			if (auto* a = scene.GetComponent<ECS::AnimationComponent>(followed); a && (mode == "Flying" ? !a->clip.starts_with("flight") : mode == "Ground" && !grounded(a->clip)))
				followed = {};
			if (auto* t = scene.GetComponent<ECS::TransformComponent>(followed))
			{
				const Vector3 p = t->transformation.position;
				const Vector3 offset = mode == "Butterfly" ? Vector3(0, 0.7f, 0.8f) : Vector3(0.6f, 2.2f, 0.6f);
				static Vector3 cam = p + offset;
				static Vector3 prev = p;
				static Vector3 heading(0, 0, 1);
				if ((p - prev).LengthSquared() > 1e-6f) { heading = p - prev; heading.Normalize(); }
				prev = p;
				if (mode == "Flying") cam = p + heading * 2.2f + Vector3(0, 0.6f, 0);
				if (mode == "Ground") cam = p + offset;
				camera.setPosition(cam);
				camera.lookAt(p);
			}
		}
	}

	animationSystem.update(timeSinceLastFrame, renderSystem.core.frameIndex);
	renderWorld.update();
	instancing.update();
	camera.updateMatrix();
	shadowMap->update(renderSystem.core.frameIndex, camera);

	sky.updateSkyParameters(params.sky, renderSystem.core.frameIndex);

	RenderContext ctx = { &camera };
	compositor->render(ctx);
	vegetationPhysics.submitted(renderSystem.core.commandQueue);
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
	vegetationPhysics.clear(physicsMgr);
	wildlifeSystem.clear();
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
		/*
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
		*/
		{
			VegetationMeshLod pineLod;
			BoundingBox pineBounds{};
			{
				auto pine = GltfLoader::load(SCENE_DIRECTORY + "meshes\\trees\\pine.gltf",
					{ batch, renderWorld, renderSystem, resources });
				if (pine.entities.size() < 2)
				{
					Logger::logError("Vegetation test pine must contain trunk and leaf meshes");
					throw std::runtime_error("Could not load vegetation test pine");
				}

				bool firstPart = true;
				for (const auto& source : pine.entities)
				{
					auto* model = resources.models.getModel(source.mesh.name, batch, { pine.path });
					auto* material = resources.materials.getMaterial(source.materialName.ends_with("bark") ? "Pine_VegetationTreeTrunk" : "Pine_VegetationTreeLeaves", batch);
					if (!model || !material)
					{
						Logger::logError("Vegetation test oak has an invalid mesh or material: " + source.materialName);
						continue;
					}
					pineLod.parts.push_back({ model, material, source.tr });
					BoundingBox bounds;
					model->bbox.Transform(bounds, source.tr.createWorldMatrix());
					if (firstPart)
						pineBounds = bounds;
					else
						BoundingBox::CreateMerged(pineBounds, pineBounds, bounds);
					firstPart = false;
				}
			}

			VegetationMeshLod pineLod1;
			pineLod1.fromDistance = 30.f;
			{
				auto pine = GltfLoader::load(SCENE_DIRECTORY + "meshes\\trees\\pine_lod1.gltf",
					{ batch, renderWorld, renderSystem, resources });
				if (pine.entities.size() < 2)
				{
					Logger::logError("Vegetation test pine must contain trunk and leaf meshes");
					throw std::runtime_error("Could not load vegetation test pine");
				}

				bool firstPart = true;
				for (const auto& source : pine.entities)
				{
					auto* model = resources.models.getModel(source.mesh.name, batch, { pine.path });
					auto* material = resources.materials.getMaterial(source.materialName.ends_with("bark") ? "Pine_VegetationTreeTrunk" : "Pine_VegetationTreeLeaves", batch);
					if (!model || !material)
					{
						Logger::logError("Vegetation test pine has an invalid mesh or material: " + source.materialName);
						continue;
					}
					pineLod1.parts.push_back({ model, material, source.tr });
					BoundingBox bounds;
					model->bbox.Transform(bounds, source.tr.createWorldMatrix());
					if (firstPart)
						pineBounds = bounds;
					else
						BoundingBox::CreateMerged(pineBounds, pineBounds, bounds);
					firstPart = false;
				}
			}

			VegetationMeshLod pineLod2;
			pineLod2.fromDistance = 80.f;
			{
				auto pine = GltfLoader::load(SCENE_DIRECTORY + "meshes\\trees\\pine_lod2.gltf",
					{ batch, renderWorld, renderSystem, resources });
				if (pine.entities.size() < 2)
				{
					Logger::logError("Vegetation test pine must contain trunk and leaf meshes");
					throw std::runtime_error("Could not load vegetation test pine");
				}

				bool firstPart = true;
				for (const auto& source : pine.entities)
				{
					auto* model = resources.models.getModel(source.mesh.name, batch, { pine.path });
					auto* material = resources.materials.getMaterial(source.materialName.ends_with("bark") ? "Pine_VegetationTreeTrunk" : "Pine_VegetationTreeLeaves", batch);
					if (!model || !material)
					{
						Logger::logError("Vegetation test oak has an invalid mesh or material: " + source.materialName);
						continue;
					}
					pineLod2.parts.push_back({ model, material, source.tr });
					BoundingBox bounds;
					model->bbox.Transform(bounds, source.tr.createWorldMatrix());
					if (firstPart)
						pineBounds = bounds;
					else
						BoundingBox::CreateMerged(pineBounds, pineBounds, bounds);
					firstPart = false;
				}
			}

			const float pineMeshHeight = pineBounds.Extents.y * 2;
			vegetationPhysics.configure({ VegetationTrunkCollider{
				pineMeshHeight * 0.02f, pineMeshHeight * 0.5f,
				{ pineBounds.Center.x, pineBounds.Center.y - pineMeshHeight * 0.25f, pineBounds.Center.z } } });
			VegetationTypeDefinition pineType;
			pineType.name = "Pine";
			pineType.meshLods.push_back(std::move(pineLod));
			pineType.meshLods.push_back(std::move(pineLod1));
			pineType.meshLods.push_back(std::move(pineLod2));
			pineType.impostor = VegetationImpostor{
				resources.materials.getMaterial("PineBillboard", batch), pineBounds.Center, pineMeshHeight, 8, 0.08f, { 160, 200 } };
			pineType.impostor->tileBorder = 1.0f / 16;
			pineType.fadeOut = { 650, 700 };
			pineType.minScale = 9 / pineMeshHeight;
			pineType.maxScale = 24 / pineMeshHeight;

			/*VegetationTypeDefinition oakType;
			oakType.name = "Oak";
			oakType.impostor = VegetationImpostor{
				resources.materials.getMaterial("OakBillboard", batch), { 0, 0.5f, 0 }, 1 };
			oakType.fadeOut = { 650, 700 };
			oakType.minScale = 9;
			oakType.maxScale = 24;*/

			auto* canopyModel = resources.models.getModel("pineProxy.mesh", batch, { "meshes\\trees" });
			auto* canopyMaterial = resources.materials.getMaterial("VegetationVoxelProxy", batch);
			if (!canopyModel || !canopyMaterial)
			{
				Logger::logError("Could not load vegetation canopy voxel proxy");
				throw std::runtime_error("Invalid vegetation canopy voxel proxy");
			}
			auto canopyProxy = [&](Vector3 center, Vector3 size)
			{
				ObjectTransformation transform;
				transform.scale = size / (Vector3(canopyModel->bbox.Extents) * 2);
				//transform.position = center - Vector3(canopyModel->bbox.Center) * transform.scale;
				return VegetationMeshPart{ canopyModel, canopyMaterial, transform };
			};
			// The first test type currently uses the pine mesh; voxelize only its upper canopy.
			pineType.voxelizationParts.push_back(canopyProxy(
				{ pineBounds.Center.x, pineBounds.Center.y + pineMeshHeight * 0.05f, pineBounds.Center.z },
				{ pineBounds.Extents.x * 0.8f, pineMeshHeight * 0.7f, pineBounds.Extents.z * 0.8f }));
			//pineType.voxelizationParts.push_back(canopyProxy({ 0, 0.65f, 0 }, { 0.5f, 0.7f, 0.5f }));

			VegetationLayerDefinition forest;
			forest.name = "Forest";
			forest.seed = 1234;
			forest.types.push_back(std::move(pineType));
			//forest.types.push_back(std::move(oakType));
			vegetation.setLayers({ std::move(forest) });
			vegetation.createChunks(renderWorld, renderSystem, resources, batch, terrain);
		}
		grass.createChunks(renderWorld, renderSystem, resources, batch, terrain);

		terrainSystem.attach("Terrain", environment);
		vegetationSystem.attach("Vegetation", environment);
		grassSystem.attach("Grass", environment);
		wildlifeSystem.loadResources(resources, batch, *renderSystem.core.device);
		wildlifeSystem.attach("Wildlife", environment);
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
