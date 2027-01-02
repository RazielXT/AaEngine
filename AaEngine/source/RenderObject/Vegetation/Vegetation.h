#pragma once

#include "RenderCore/RenderSystem.h"
#include "Resources/GraphicsResources.h"
#include "Resources/Compute/ComputeShader.h"
#include "Scene/EntityGeometry.h"
#include "Scene/RenderObject.h"
#include "RenderObject/Terrain/TerrainGridParams.h"
#include <memory>
#include <functional>

class RenderWorld;
class ProgressiveTerrain;

struct VegetationMeshPart
{
	VertexBufferModel* model{};
	MaterialInstance* material{};
	ObjectTransformation transform{};
};

struct VegetationMeshLod
{
	float fromDistance{};
	std::vector<VegetationMeshPart> parts;
};

struct VegetationDistanceRange
{
	float start{};
	float end{};
};

struct VegetationImpostor
{
	MaterialInstance* material{};
	Vector3 center{};
	float size = 1;
	float gridSize = 8;
	float depthScale = 0.08f;
	VegetationDistanceRange transition{};
	// Fraction of each atlas tile reserved on each edge; size excludes this border.
	float tileBorder = 0;
	bool castsShadows = true;
	std::optional<VegetationDistanceRange> shadowFade;
	float shadowDistanceVariation = 0;
	// Additional main-view-only residency; endpoints include the final visual fade.
	std::optional<VegetationDistanceRange> farFadeOut;

	float getQuadSize() const { return size / (1 - 2 * tileBorder); }
};

struct VegetationTypeDefinition
{
	std::string name;
	std::vector<VegetationMeshLod> meshLods;
	std::optional<VegetationImpostor> impostor;
	VegetationDistanceRange fadeOut;
	float minScale = 1;
	float maxScale = 1;
	std::vector<VegetationMeshPart> voxelizationParts;
};

// Types in one layer share a placement dispatch and compete for its candidate positions.
struct VegetationLayerDefinition
{
	std::string name;
	ShaderRef placementShader{ "terrain/vegetation/vegetationFindCS.hlsl", "main", "cs_6_6" };
	UINT seed{};
	std::vector<VegetationTypeDefinition> types;
};

class VegetationFindComputeShader : public ComputeShader
{
public:
	struct Input
	{
		UINT terrainTexture;
		float terrainHeight;
		Vector2 terrainOffset;
		Vector2 chunkWorldSize;
		Vector2 subUvOffset;
		Vector2 subUvScale;
		UINT noiseTexture;
		UINT subgroupBase;
		UINT typeBase;
		UINT typeCount;
		UINT seed;
		float terrainWorldSize;
	};

	void dispatch(ID3D12GraphicsCommandList*, const Input&, ID3D12Resource* types, ID3D12Resource* instances, ID3D12Resource* metadata);
};

class VegetationUpdateComputeShader : public ComputeShader
{
public:
	struct Input
	{
		XMFLOAT4 frustumPlanes[6];
		Vector3 cameraPosition;
		float chunkSize;
		float boundsPadding;
		float maxDistance;
		UINT typeCount;
		UINT viewMode{};
		Vector3 voxelCenter{};
		float voxelExtent{};
	};

	void dispatch(ID3D12GraphicsCommandList*, const Input&, ID3D12Resource* instances, ID3D12Resource* metadata,
		ID3D12Resource* types, D3D12_GPU_VIRTUAL_ADDRESS ranges, ID3D12Resource* visible, UINT subgroupCount);
};

class VegetationBucketsComputeShader : public ComputeShader
{
public:
	void dispatch(ID3D12GraphicsCommandList*, UINT bucketCount, UINT commandCount, ID3D12Resource* commandInfo,
		D3D12_GPU_VIRTUAL_ADDRESS ranges, D3D12_GPU_VIRTUAL_ADDRESS commands, bool clear);
};

struct VegetationTile
{
	XMINT2 worldCoord{};
	bool dirty = true;
};

class Vegetation
{
public:
	struct PlacementBuffers
	{
		ID3D12Resource* instances{};
		ID3D12Resource* subgroups{};
		UINT subgroupCount{};
		float chunkSize{};
	};
	// Called on the graphics command list after placement updates, including when placement is frozen.
	std::function<void(ID3D12GraphicsCommandList*, const PlacementBuffers&)> postUpdateCallback;
	void initialize(RenderSystem&, GraphicsResources&, ResourceUploadBatch&);
	// Configure before createChunks; an empty list disables vegetation.
	void setLayers(std::vector<VegetationLayerDefinition>);
	void enableUpdating(bool enabled);
	void clear();
	void detach(RenderWorld&);
	const std::vector<RenderEntity*>& getRenderEntities() const { return entities; }
	RenderEntity* getRenderEntity() const { return entities.empty() ? nullptr : entities.front(); }
	void createChunks(RenderWorld&, RenderSystem&, GraphicsResources&, ResourceUploadBatch&, const ProgressiveTerrain&);
	void update(ID3D12GraphicsCommandList*, const Vector3& cameraPos, const ProgressiveTerrain&);
	void updateCulling(ID3D12GraphicsCommandList*, const Camera& cullCamera, const Camera& distanceCamera,
		const ProgressiveTerrain&, UINT viewIndex = 0, float voxelExtent = 0);
	void notifyPlacementConsumers(ID3D12GraphicsCommandList*, const ProgressiveTerrain&) const;
	static float getMaximumFarFadeDistance(const VegetationTypeDefinition&, const TerrainGridParams&);

	static constexpr UINT ChunksPerTerrainTile = 2;
	static constexpr UINT VegGridSize = ChunksPerTerrainTile * 2;
	static constexpr UINT FarGridSize = VegGridSize + 2;
	static constexpr UINT SubgroupsPerDim = 8;
	static constexpr UINT SubgroupCount = SubgroupsPerDim * SubgroupsPerDim;
	static constexpr UINT TotalChunks = VegGridSize * VegGridSize;
	static constexpr UINT MaxItemsPerSubgroup = 1024;
	static constexpr UINT TotalSubgroups = TotalChunks * SubgroupCount;
	static constexpr UINT MaxTotalItems = TotalSubgroups * MaxItemsPerSubgroup;
	static constexpr UINT MaxMeshLods = 4;
	static constexpr UINT SceneViewCount = 5;
	static constexpr UINT VoxelizationView = SceneViewCount;
	static constexpr UINT ViewCount = SceneViewCount + 1;

private:
	struct Layer
	{
		std::unique_ptr<VegetationFindComputeShader> placement;
		UINT typeBase{};
		UINT typeCount{};
		UINT definitionIndex{};
	};
	struct Draw
	{
		UINT bucket{};
		const VegetationMeshPart* part{};
		const VegetationImpostor* impostor{};
		bool voxelization{};
		IndirectEntityGeometry indirect[ViewCount];
		GeometryViews<RenderViewId_ShadowCascade0, RenderViewId_ShadowCascade1,
			RenderViewId_ShadowCascade2, RenderViewId_ShadowCascade3> views;
	};

	void regenerateDirtyTiles(ID3D12GraphicsCommandList*, const ProgressiveTerrain&);
	void updateEntityPositions(const TerrainGridParams&, float chunkSize);
	void moveGrid(XMINT2 center);
	UINT gridSize() const { return farTier ? FarGridSize : VegGridSize; }
	UINT chunksPerLayer() const { return farTier ? FarGridSize * FarGridSize - TotalChunks : TotalChunks; }

	std::vector<VegetationTile> tiles;
	bool farTier = false;
	std::unique_ptr<Vegetation> farVegetation;
	XMINT2 gridCenterChunk{};
	std::vector<VegetationLayerDefinition> definitions;
	std::vector<Layer> layers;
	std::vector<std::unique_ptr<Draw>> draws;
	std::vector<RenderEntity*> entities;
	VegetationUpdateComputeShader countCS;
	VegetationUpdateComputeShader scatterCS;
	VegetationBucketsComputeShader clearBucketsCS;
	VegetationBucketsComputeShader prefixCS;
	bool updatingEnabled = true;
	bool placementReady = false;
	UINT bucketCount{};
	UINT typeCount{};
	UINT subgroupCount{};
	float boundsPadding{};
	float maxDistance{};
	float maxShadowDistance{};

	ComPtr<ID3D12CommandSignature> commandSignature;
	ComPtr<ID3D12Resource> commandBuffer;
	ComPtr<ID3D12Resource> commandInfoBuffer;
	ComPtr<ID3D12Resource> defaultMetaBuffer;
	ComPtr<ID3D12Resource> indexBuffer;
	ComPtr<ID3D12Resource> infoBuffer;
	ComPtr<ID3D12Resource> typeBuffer;
	ComPtr<ID3D12Resource> placementTypeBuffer;
	ComPtr<ID3D12Resource> subgroupMetaBuffer;
	ComPtr<ID3D12Resource> bucketRanges;
	ComPtr<ID3D12Resource> visibleBuffer[ViewCount];
	FileTexture* noiseTexture{};
};
