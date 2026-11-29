#include "PostProcessCommon.hlsl"

Texture2D historyTex : register(t0);
Texture2D blurredTex : register(t1);
Texture2D<float> ageTex : register(t2);

static const float MaxAge = 8.0f;

// Display-only filter: young (low sample count) history is replaced by its spatially blurred version.
float4 PSMain(VS_OUTPUT input) : SV_TARGET
{
	float4 history = historyTex.Load(int3(input.Position.xy, 0));
	float4 blurred = blurredTex.Load(int3(input.Position.xy, 0));
	float age = ageTex.Load(int3(input.Position.xy, 0));

	float freshness = saturate(1.5f - age / MaxAge);

	return lerp(history, blurred, freshness);
}
