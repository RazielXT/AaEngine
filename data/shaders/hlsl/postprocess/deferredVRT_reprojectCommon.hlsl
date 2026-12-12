#pragma once

#include "WorldReconstruction.hlsl"

// History consistency test shared by the age, accumulation and ReSTIR temporal passes.
// A previous-frame texel is accepted when its world position lies on the plane of the current
// surface point (tolerance scaled by view distance plus the point's own object motion) and the
// normals agree. Unlike a relative depth test this stays tight for nearby surfaces (bike over road),
// is exact for static geometry under fast camera motion, and stays independent of slope.

// Matches PrepareFrameTask::VgiReprojectionData
struct VgiReprojectionParams
{
	float4x4 InvViewProjection;     // current frame, jittered
	float4x4 PrevViewProjection;    // previous frame, jittered
	float4x4 PrevInvViewProjection; // previous frame, jittered
	float3 CameraPosition;
	float Padding0;
	float2 JitterDelta;             // jitter change in full-res render pixels, motion vectors don't contain it
	float2 Padding1;
};

// Plane distance tolerance as a fraction of view distance
static const float VgiPlaneTolerance = 0.01f;
// Extra plane tolerance per pixel of object motion (in world size of one pixel), as objects
// can move along the view direction too and motion vectors only show the screen-space part
static const float VgiObjectMotionTolerance = 1.0f;
// Minimal normal agreement (cos ~37 deg, allows normal-mapped neighbours)
static const float VgiNormalThreshold = 0.8f;

// Motion-limited history (age pass): history covers at most this much on-screen travel in
// half-res pixels, but never fewer than VgiMinMovingAge frames. Static pixels are unlimited.
static const float VgiMotionHistoryPixels = 16.0f;
static const float VgiMinMovingAge = 4.0f;

struct VgiSurface
{
	float3 position;
	float3 normal;
	float tolerance;
	bool valid;
};

float2 VgiFullResUv(int2 lowPixel, float2 fullSize)
{
	// GI texel p corresponds to full-res texel 2*p (top-left of its 2x2 block)
	return (float2(lowPixel * 2) + 0.5f) / fullSize;
}

// motionPixels: full-res motion vector at full-res texel 2*lowPixel (without jitter)
VgiSurface VgiCurrentSurface(VgiReprojectionParams r, int2 lowPixel, float depth, float3 normal, float2 motionPixels, float2 fullSize)
{
	VgiSurface s;
	s.normal = normal;
	s.valid = depth > 0.0f && any(normal != 0.0f);

	float2 uv = VgiFullResUv(lowPixel, fullSize);
	s.position = ReconstructWorldPosition(uv, depth, r.InvViewProjection);

	// World size of one full-res pixel at this depth
	float3 neighbour = ReconstructWorldPosition(uv + float2(1.0f / fullSize.x, 0), depth, r.InvViewProjection);
	float worldPerPixel = length(neighbour - s.position);

	// Object motion = actual previous position minus where camera motion alone would put this point
	float objectMotion = 0;
	float4 prevClip = mul(float4(s.position, 1), r.PrevViewProjection);
	if (prevClip.w > 0.0f)
	{
		float2 prevNdc = prevClip.xy / prevClip.w;
		float2 cameraPrev = float2(prevNdc.x * 0.5f + 0.5f, 0.5f - prevNdc.y * 0.5f) * fullSize;
		float2 actualPrev = float2(lowPixel * 2) + 0.5f + motionPixels + r.JitterDelta;
		objectMotion = length(actualPrev - cameraPrev);
	}

	s.tolerance = VgiPlaneTolerance * length(s.position - r.CameraPosition) + VgiObjectMotionTolerance * objectMotion * worldPerPixel;
	return s;
}

bool VgiHistoryMatches(VgiReprojectionParams r, VgiSurface s, int2 prevLowPixel, float prevDepth, float3 prevNormal, float2 fullSize)
{
	if (!s.valid || prevDepth <= 0.0f || dot(s.normal, prevNormal) < VgiNormalThreshold)
		return false;

	float3 prevPosition = ReconstructWorldPosition(VgiFullResUv(prevLowPixel, fullSize), prevDepth, r.PrevInvViewProjection);
	return abs(dot(s.normal, prevPosition - s.position)) <= s.tolerance;
}
