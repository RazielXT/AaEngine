#pragma once

#include "hlsl/common/NormalDecoding.hlsl"

static const float WATER_IOR = 1.333f;
static const float WATER_ROUGHNESS = 0.08f;

// All water normal targets store world XZ; the height field has positive Y.
float3 DecodeWaterNormal(float2 xz)
{
	return normalize(DecodeNormalSNORM(xz));
}

float WaterFilteredRoughness(Texture2D<float2> normals, Texture2D<float4> colors, int2 pixel, float3 normal)
{
	const int2 offsets[2] = { int2(1, 0), int2(0, 1) };
	float variance = 0;
	[unroll]
	for (int i = 0; i < 2; i++)
	{
		int2 tap = pixel + offsets[i];
		if (colors.Load(int3(tap, 0)).a > 0)
		{
			float3 difference = DecodeWaterNormal(normals.Load(int3(tap, 0))) - normal;
			variance += dot(difference, difference);
		}
	}
	return sqrt(WATER_ROUGHNESS * WATER_ROUGHNESS + min(0.06f, 0.25f * variance));
}

float WaterFresnel(float cosIncident, bool underwater)
{
	float eta = underwater ? WATER_IOR : 1.0f / WATER_IOR;
	float sinTransmittedSquared = eta * eta * saturate(1 - cosIncident * cosIncident);
	if (sinTransmittedSquared >= 1)
		return 1;

	float cosTransmitted = sqrt(1 - sinTransmittedSquared);
	float rs = (eta * cosIncident - cosTransmitted) / max(eta * cosIncident + cosTransmitted, 1e-6f);
	float rp = (cosIncident - eta * cosTransmitted) / max(cosIncident + eta * cosTransmitted, 1e-6f);
	return saturate(0.5f * (rs * rs + rp * rp));
}

float3 WaterTransmittance(float distance)
{
	return exp(-float3(0.035f, 0.012f, 0.006f) * max(distance, 0));
}

float WaterVisibility(float distance, float visibilityDistance)
{
	return 1 - smoothstep(0, 1, distance / max(visibilityDistance, 0.0001f));
}

float3 WaterTransmittance(float distance, float visibilityDistance)
{
	return WaterTransmittance(distance) * WaterVisibility(distance, visibilityDistance);
}
