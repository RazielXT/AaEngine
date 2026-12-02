#pragma once

// Reflection data target layout (half res, RGBA16F):
// x = blur sigma in half res pixels, y = reflector distance from camera (0 = no reflector), z = reflector type, w = reflector depth
static const float REFLECTOR_OPAQUE = 0.0f;
static const float REFLECTOR_WATER = 1.0f;

// Matches previous fixed water blur (2x Gaussian 3x3 at half res)
static const float WATER_BLUR_SIGMA = 1.0f;
static const float MAX_BLUR_SIGMA = 10.0f;
static const float MIN_BLUR_SIGMA = 0.1f;

// Relative reflector distance difference tolerated by bilateral filters
static const float REFLECTION_DEPTH_TOLERANCE = 0.03f;

bool HasReflector(float4 data)
{
	return data.y > 0;
}

bool IsWaterReflector(float4 data)
{
	return data.z > 0.5f;
}
