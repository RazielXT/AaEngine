#pragma once

#include "Resources/Shader/ShaderDataBuffers.h"
#include "Resources/Compute/WaterSimCS.h"
#include "Resources/GraphicsResources.h"
#include "Resources/Textures/TextureResources.h"
#include "Resources/Compute/TextureToMeshCS.h"
#include "Resources/Compute/CopyTexturesCS.h"
#include "Resources/Compute/GenerateMipsComputeShader.h"
#include "Resources/Compute/TerrainGenerationCS.h"
#include "Resources/Compute/CameraWaterStateCS.h"
#include "RenderObject/WaterSim/WaterSimInteraction.h"
#include "RenderObject/Terrain/GridMesh.h"
#include <mutex>

class RenderWorld;

class WaterSim
{
public:
	static constexpr UINT HeightmapSize = 1024;
	static constexpr float DefaultInitialWaterLevel = 20.0f;

	WaterSim();
	~WaterSim();

	void initializeGpuResources(RenderSystem& renderSystem, GraphicsResources& resources, ResourceUploadBatch& batch);
	void initializeTarget(RenderSystem& renderSystem, const GpuTexture2D& texture, RenderWorld& w, Vector2 size, Vector3 center);
	void configureTarget(Vector2 size, Vector3 origin, float terrainHeight, float surfaceHeight);
	void detach(RenderWorld& renderWorld);

	// Call between frames. Inputs must remain unchanged in NON_PIXEL_SHADER_RESOURCE
	// state, with valid SRVs, until replaced. To edit an input, first wait for GPU
	// work, update it, and call its setter again. Inputs map texel-for-texel to bounds.
	// Water: HeightmapSize square R32_FLOAT in simulation units, not world Y.
	// Terrain: HeightmapSize square R16_UNORM or R32_FLOAT normalized heights.
	void setInitialWaterLevel(RenderSystem& renderSystem, float height = DefaultInitialWaterLevel);
	bool setInitialWaterHeight(RenderSystem& renderSystem, const GpuTexture2D& texture);
	bool setInitialWaterHeightMap(RenderSystem& renderSystem, const FileTexture& texture, float minimum, float maximum);
	bool setTerrainHeightmap(RenderSystem& renderSystem, const GpuTexture2D& texture);

	void update(RenderSystem& renderSystem, ID3D12GraphicsCommandList* commandList, float dt, UINT frameIdx, Vector3 cameraPos);
	void updateCompute(RenderSystem& renderSystem, ID3D12GraphicsCommandList* commandList, float dt, UINT frameIdx);
	void clear();

	void enableLodUpdating(bool enable);
	void enableWaterUpdating(bool enable);

	void prepareForRendering(ID3D12GraphicsCommandList* commandList);
	void prepareAfterRendering(ID3D12GraphicsCommandList* commandList);
	RenderEntity* getRenderEntity() const { return entity; }

	struct WaterAdjustment
	{
		Vector3 worldPosition;
		float radius;
		float heightDelta;
	};
	void addAdjustment(const WaterAdjustment& adjustment);

	struct WaterBounds
	{
		Vector3 center; // Minimum X/Z of the padded simulation bounds.
		Vector2 size;
	};
	WaterBounds getWaterBounds() const { return { worldCenter, worldSize }; }
	WaterBounds getPlaneBounds() const { return { planeOrigin, planeSize }; }
	uint64_t getSimulationRevision() const { return simulationRevision; }

	// Water interaction query system
	using InteractionQuery = WaterSimInteraction::Query;
	using InteractionResult = WaterSimInteraction::Result;
	static constexpr UINT MaxInteractionQueries = WaterSimInteraction::MaxQueries;

	void submitInteractionQueries(const std::vector<InteractionQuery>& queries);
	bool consumeInteractionResults(std::vector<InteractionResult>& outResults);

private:

	bool waterInitialization = true;
	Vector3 lastCameraPos{};

	const float DtPerUpdate = 1 / 60.f;
	float updateDt = DtPerUpdate;
	UINT waterCurrentIdx = 0;

	void resetSimulation();
	WaterInitializeCS initializeWaterCS;
	WaterSimContinuityComputeShader continuityComputeShader;
	WaterSimMomentumComputeShader momentumComputeShader;

	WaterTextureToTextureCS waterToTextureCS;

	WaterAdjustCS waterAdjustCS;
	WaterSmoothCS waterSmoothCS;

	ComPtr<ID3D12Resource> terrainHeight;
	UINT terrainHeightSrvIndex{};
	ComPtr<ID3D12Resource> initialWaterHeight;
	UINT initialWaterHeightSrvIndex{};
	float initialWaterLevel = DefaultInitialWaterLevel;
	float initialWaterMaximum{};
	UINT initialWaterMode{};
	uint64_t simulationRevision{};
	GpuTexture2D waterHeight[FrameCount];
	GpuTexture2D waterVelocity[FrameCount];

	GpuTexture2D waterHeightMeshTexture;

	GpuTexture2D waterNormalTexture;
	std::vector<ShaderTextureViewUAV> waterNormalTextureMips;

	GpuTexture2D waterFlowTexture;
	std::vector<ShaderTextureViewUAV> waterFlowTextureMips;

	GenerateXYMips4xCS generateXYMips4xCS;
	CameraWaterStateCS cameraWaterStateCS;

	VertexBufferModel waterModel;
	MaterialInstance* waterMaterial{};

	bool updateWater = true;
	bool updateLod = true;

	Vector2 worldSize{};
	Vector3 worldCenter{};
	Vector2 planeSize{};
	Vector3 planeOrigin{};
	float worldHeightScale = 20.0f;

	std::mutex adjustmentsMutex;
	std::vector<WaterAdjustment> pendingAdjustments;

	RenderEntity* entity{};
	GridInstanceMesh waterGridMesh;
	GridLODSystem waterGridTiles;
	GridLodTiles lodTiles;

	WaterSimInteraction interaction;

	ComPtr<ID3D12Resource> sceneRenderingStateBuffer;
	bool sceneRenderingStateInitialized = false;
	bool sceneRenderingStateNeedsReset = true;
};
