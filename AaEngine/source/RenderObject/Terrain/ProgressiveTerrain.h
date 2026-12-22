#pragma once

#include "RenderObject/Terrain/GridMesh.h"
#include "RenderObject/Terrain/TerrainGridParams.h"
#include "ResourceUploadBatch.h"
#include "RenderCore/GpuTexture.h"
#include "Resources/Compute/TerrainGenerationCS.h"
#include "Resources/Compute/TextureToMeshCS.h"
#include "Resources/Compute/GenerateMipsComputeShader.h"
#include <functional>
#include "RenderCore/GpuTextureReadback.h"
#include "Resources/Model/VertexBufferModel.h"

class RenderWorld;
class RenderEntity;
class RenderSystem;
struct GraphicsResources;
class ShadowMaps;

class ProgressiveTerrain
{
public:

	ProgressiveTerrain();
	~ProgressiveTerrain();

	void initialize(RenderSystem& renderSystem, GraphicsResources& resources, ResourceUploadBatch& batch, RenderWorld& renderWorld);
	void detach(RenderWorld& renderWorld);
	RenderEntity* getRenderEntity() const { return entity; }

	void update(ID3D12GraphicsCommandList* commandList, const Camera& cam, const ShadowMaps& shadows, UINT frameIdx);
	void updateFinish();

	bool updateLod = true;

	UINT getCenterHeightmapSrvIndex() const;
	UINT getHeightmapSrvIndex(XMINT2 worldChunk) const;

	GpuTexture2D& getHeightmap(XMINT2 worldChunk);
	Vector3 getHeightmapPosition(XMINT2 worldChunk) const;
	XMINT2 getResidentGridCenter() const { return gridCenterChunk; }
	Vector2 getResidentWorldMin() const
	{
		const auto p = params.chunkWorldMin({ gridCenterChunk.x - static_cast<int>(GridsSize / 2),
			gridCenterChunk.y - static_cast<int>(GridsSize / 2) }, params.tileSize);
		return { p.x, p.z };
	}

	// Call between frames. The output must be an R16_UNORM or R32_FLOAT UAV in
	// NON_PIXEL_SHADER_RESOURCE state; keep its resource and descriptors alive
	// until the next terrain update has completed on the GPU. The request samples
	// the chunks resident at that update; uncovered texels receive 1.0. Consumers
	// on other queues must wait for the terrain update before reading the output.
	bool scheduleHeightmap(RenderSystem& renderSystem, const GpuTexture2D& output, Vector2 worldMin, Vector2 worldSize);

	TerrainGridParams params;

	std::vector<XMINT2> regeneratedChunks;

	// Called at the end of update() with the command list, after terrain regeneration.
	// External systems can use this to issue GPU commands (e.g. readback copies).
	std::function<void(ID3D12GraphicsCommandList*, ProgressiveTerrain&)> postUpdateCallback;

	constexpr static UINT GridsSize = TerrainGridParams::GridsSize;

protected:

	GridLODSystem terrainLod;
	GridLodTiles terrainLodTiles[9];

	// Single entity covering the whole 5x5 grid. Each render view (main + 4 shadow cascades +
	// 4 voxelize) gets one combined instancing buffer holding tiles from all chunks.
	GridInstanceMesh mesh;
	GridInstanceMesh shadowMesh[4];
	GridInstanceMesh voxelizeMesh[4];

	GeometryViews<RenderViewId_ShadowCascade0, RenderViewId_ShadowCascade1, RenderViewId_ShadowCascade2, RenderViewId_ShadowCascade3, RenderViewId_Voxelize0, RenderViewId_Voxelize1, RenderViewId_Voxelize2, RenderViewId_Voxelize3, RenderViewId_VoxelizeShadowMap> geometryViews;
	RenderEntity* entity{};

	GpuTexture2D terrainGridHeight[GridsSize][GridsSize];
	GpuTexture2D terrainGridNormal[GridsSize][GridsSize];
	std::vector<ShaderTextureViewUAV> terrainGridNormalMips[GridsSize][GridsSize];

	struct MinMax
	{
		GpuTexture2D terrainHeightMinMax;
		GpuTexture2D terrainHeightMinMaxLow;
		GpuTextureReadback readback;
		bool scheduledReadback{};
		HeightmapMinMax minmaxData;

#ifdef TERRAIN_MINMAX_DEBUG
		RenderEntity* debugEntities[16 * 16][2];
#endif
	}
	minmax [GridsSize][GridsSize];

	XMINT2 gridCenterChunk = { 0, 0 };
	XMINT2 chunkWorldCoord[GridsSize][GridsSize]{};
	bool chunkDirty[GridsSize][GridsSize]{};

	VertexBufferModel terrainModel;

	FileTexture* terrainTexture;

	TerrainHeightmapCS generateHeightmapCS;
	TerrainExtractHeightmapCS extractHeightmapCS;
	HeightmapMinMaxCS heightmapMinMaxCS;
	HeightmapMinMaxCS heightmapMinMaxCS2;
	GenerateHeightmapNormalsCS heightmapToNormalCS;
	GenerateXYMips4xCS generateNormalMipsCS;

	void regenerateChunk(ID3D12GraphicsCommandList* commandList, int x, int y);
	void generateScheduledHeightmaps(ID3D12GraphicsCommandList* commandList);

	struct HeightmapRequest
	{
		ComPtr<ID3D12Resource> output;
		UINT outputUavIndex;
		XMUINT2 dimensions;
		Vector2 worldMin;
		Vector2 worldSize;
	};
	std::vector<HeightmapRequest> heightmapRequests;

	void dispatchChunkUpdates(const Camera& camera, const ShadowMaps& shadows, UINT frameIdx);
	void runChunkUpdateThread(UINT threadIndex);
	void waitForChunkUpdates();

	struct AsyncWork
	{
		HANDLE eventBegin{};
		HANDLE eventFinish{};
		std::thread worker;
	};
	std::array<AsyncWork, 1 + 4 + 4> chunkUpdateThreads;

	struct 
	{
		const Camera* camera{};
		const ShadowMaps* shadows{};
		UINT frameIdx{};
		bool running = true;
	}
	updateCtx;
};