#include "hlsl/common/SceneRenderingState.hlsl"
#include "hlsl/common/Srgb.hlsl"

cbuffer CameraWaterStateParams : register(b0)
{
	uint TexIdWaterHeight;
	float DeltaTime;
	float2 worldCenter;
	float2 worldSize;
	float3 cameraPosition;
	float waterHeight;
	float waterHeightStart;
	float dryingSpeed;
	uint resetState;
	float3 waterColor;
	float waterVisibilityDistance;
};

RWStructuredBuffer<SceneRenderingStateParams> SceneRenderingState : register(u0);

SamplerState LinearSampler : register(s0);

[numthreads(1, 1, 1)]
void CSMain(uint3 DTid : SV_DispatchThreadID)
{
	if (resetState == 2)
	{
		SceneRenderingStateParams emptyState = (SceneRenderingStateParams)0;
		SceneRenderingState[0] = emptyState;
		return;
	}
	SceneRenderingStateParams state = SceneRenderingState[0];
	if (resetState != 0)
	{
		state.WaterColor = 0.0f;
		state.Underwater = 0.0f;
		state.UnderwaterDepth = 0.0f;
	}
	float previous = (resetState != 0) ? 0.0f : state.Underwater;

	float nextState = max(0.0f, previous - dryingSpeed * DeltaTime);
	float waterDepth = 0.0f;

	float2 uv = (cameraPosition.xz - worldCenter) / worldSize;
	bool inBounds = all(uv >= 0.0f.xx) && all(uv <= 1.0f.xx);
	if (inBounds)
	{
		uv = (uv * 960.0f + 32.0f) / 1024.0f;
		Texture2D<float> WaterHeight = ResourceDescriptorHeap[TexIdWaterHeight];
		float waterH = WaterHeight.SampleLevel(LinearSampler, uv, 0) / 50.f;
		float waterHeightWorld = waterH * waterHeight + waterHeightStart;
		if (cameraPosition.y < waterHeightWorld)
		{
			nextState = 1.0f;
			waterDepth = waterHeightWorld - cameraPosition.y;
		}
	}

	state.Underwater = saturate(nextState);
	state.UnderwaterDepth = waterDepth;
	state.WaterColor = lerp(state.WaterColor, SrgbToLinear(waterColor), state.Underwater);
	state.WaterVisibilityDistance = max(waterVisibilityDistance, 0.0001f);

	SceneRenderingState[0] = state;
}