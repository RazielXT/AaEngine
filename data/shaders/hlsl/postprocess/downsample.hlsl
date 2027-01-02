#include "PostProcessCommon.hlsl"

float2 ViewportSizeInverse;
float DeltaTime;

Texture2D colorMap : register(t0);
Texture2D brightnessMap : register(t1);
SamplerState LinearSampler : register(s0);
SamplerState DepthSampler : register(s0);

float4 PSLoadThrough(VS_OUTPUT input) : SV_TARGET
{
    return colorMap.SampleLevel(DepthSampler, input.TexCoord, 0);
}

float4 PSDownsample3x3(VS_OUTPUT input) : SV_TARGET
{
    float4 accum = float4(0.0f, 0.0f, 0.0f, 0.0f);

	float2 texOffset[9] = {
		-1.0, -1.0,
		 0.0, -1.0,
		 1.0, -1.0,
		-1.0,  0.0,
		 0.0,  0.0,
		 1.0,  0.0,
		-1.0,  1.0,
		 0.0,  1.0,
		 1.0,  1.0
	};

	for( int i = 0; i < 9; i++ )
    {
        accum += colorMap.Sample(LinearSampler, input.TexCoord + ViewportSizeInverse * texOffset[i]);
    }
    
	// take average of 9 samples
	accum *= 0.1111111111111111;
	return accum;
}

// adaptation speed limits in brightness units per second, most of the visible change is between 0.1 and 0.27
static const float AdaptToLightSpeed = 0.2f;
static const float AdaptToDarkSpeed = 0.1f;

float calculateNextBrightness(float lastBrightness, float currentBrightness, float deltaTime)
{
    lastBrightness = saturate(lastBrightness);
    float change = saturate(pow(currentBrightness, 1.0/2.233)) - lastBrightness;

    return lastBrightness + clamp(change, -AdaptToDarkSpeed * deltaTime, AdaptToLightSpeed * deltaTime);
}


float4 PSDownsample3x3Exposure(VS_OUTPUT input) : SV_TARGET
{
    float4 accum = float4(0.0f, 0.0f, 0.0f, 0.0f);

	float2 texOffset[9] = {
		-1.0, -1.0,
		 0.0, -1.0,
		 1.0, -1.0,
		-1.0,  0.0,
		 0.0,  0.0,
		 1.0,  0.0,
		-1.0,  1.0,
		 0.0,  1.0,
		 1.0,  1.0
	};

	for( int i = 0; i < 9; i++ )
    {
        accum += colorMap.Sample(LinearSampler, input.TexCoord + ViewportSizeInverse * texOffset[i]);
    }
    
	// take average of 9 samples
	accum *= 0.1111f;

	float brightness = brightnessMap.Load(int3(0,0,0)).r;

	accum.r = calculateNextBrightness(brightness, accum.r, DeltaTime);

	return accum;
}
