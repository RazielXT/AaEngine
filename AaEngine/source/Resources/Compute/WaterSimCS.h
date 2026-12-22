#pragma once

#include "Resources/Compute/ComputeShader.h"
#include "Utils/MathUtils.h"

struct WaterSimTextures
{
	UINT heighMapId;
	UINT waterMapId;
	UINT velocityMapId;
	UINT outWaterMapId;
	UINT outVelocityMapId;
};

class WaterInitializeCS : public ComputeShader
{
public:
	void dispatch(ID3D12GraphicsCommandList* commandList, UINT gridSize, UINT sourceHeight,
		UINT outputHeight, UINT outputVelocity, UINT mode, float flatHeight, float maximumHeight);
};

class WaterSimMomentumComputeShader : public ComputeShader
{
public:

	void dispatch(ID3D12GraphicsCommandList* commandList, UINT gridSize, float dt, float spacing, WaterSimTextures);
};

class WaterSimContinuityComputeShader : public ComputeShader
{
public:

	void dispatch(ID3D12GraphicsCommandList* commandList, UINT gridSize, float dt, float spacing, WaterSimTextures);
};

class WaterMeshTextureCS : public ComputeShader
{
public:

	struct InputParams
	{
		XMUINT2 gridSize;
		UINT ResIdHeightMap;
		UINT ResIdWaterMap;
		UINT ResIdVelocityMap;
		UINT ResIdColorMap;
	};
	void dispatch(ID3D12GraphicsCommandList* commandList, InputParams);
};

class WaterAdjustCS : public ComputeShader
{
public:

	void dispatch(ID3D12GraphicsCommandList* commandList, UINT gridSize, XMFLOAT2 center, float radius, float heightDelta, UINT waterMap);
};

class WaterSmoothCS : public ComputeShader
{
public:

	void dispatch(ID3D12GraphicsCommandList* commandList, UINT gridSize, float smoothFactor, UINT heightMapId, UINT waterMapId, UINT outWaterMapId);
};
