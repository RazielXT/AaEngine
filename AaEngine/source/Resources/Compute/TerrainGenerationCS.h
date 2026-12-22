#pragma once

#include "Resources/Compute/ComputeShader.h"
#include "Utils/MathUtils.h"
#include <array>

class TerrainExtractHeightmapCS : public ComputeShader
{
public:
	static constexpr UINT ChunkCount = 5;

	struct Input
	{
		Vector2 worldMin;
		Vector2 worldSize;
		Vector2 gridWorldMin;
		float inverseChunkSize;
		UINT output;
		XMUINT2 dimensions;
		XMINT2 gridMinChunk;
		std::array<UINT, 28> heightmaps;
	};

	void dispatch(ID3D12GraphicsCommandList* commandList, const Input& input);
};

class TerrainHeightmapCS : public ComputeShader
{
public:

	struct Input
	{
		XMINT2 offset;
		UINT noiseTex;
	};
	void dispatch(ID3D12GraphicsCommandList* commandList, UINT w, UINT h, D3D12_GPU_DESCRIPTOR_HANDLE output, Input);
};

class HeightmapMinMaxCS : public ComputeShader
{
public:

	void dispatch(ID3D12GraphicsCommandList* commandList, UINT w, UINT h, D3D12_GPU_DESCRIPTOR_HANDLE heightmap, D3D12_GPU_DESCRIPTOR_HANDLE output);
};