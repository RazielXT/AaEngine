#include "deferredVRT_restirCommon.hlsl"
#include "deferredVRT_denoiseCommon.hlsl"

cbuffer CB0 : register(b0)
{
	float4x4 InvViewProjectionMatrix;
	uint2 ViewportSize;
	uint TexIdNormal;
	uint TexIdDepth;
	uint TexIdMotion;
	uint TexIdAge;
	uint ResIdOutput;
	uint RayCount;
	uint FrameCounter;
	uint HistoryValid;
	uint TexIdDepthPrev;
	uint TexIdNormalPrev;
	float2 JitterDelta; // jitter change in full-res render pixels, motion vectors don't contain it
};

// Disabled switches become a runtime condition that is never true (C++ passes HistoryValid 0/1)
// instead of compiling the code out, so every resource stays bound and the root signature
// layout keeps matching DeferredVrtRestirTemporalCS::dispatch.
#define RESTIR_ENABLED (VRT_RESTIR || HistoryValid > 1u)
#define RESTIR_TEMPORAL_ENABLED ((VRT_RESTIR && VRT_RESTIR_TEMPORAL) || HistoryValid > 1u)

cbuffer SceneVoxelInfo : register(b1)
{
	AnisoSeparateSceneVoxelCbufferIndexed VoxelInfo;
};

cbuffer SkyParamsBuffer : register(b2)
{
	SkyParams Sky;
}

SamplerState LinearSampler : register(s0);

RWStructuredBuffer<DeferredVrtReservoir> Reservoirs : register(u0);
RWStructuredBuffer<DeferredVrtReservoir> PrevReservoirs : register(u1);
RWStructuredBuffer<DeferredVrtAccumulatedResult> AccumulatedResults : register(u2);

// Geometry match for reprojected taps (same test as the age pass)
static const float ReprojectDepthSigma = 0.3f;
static const float ReprojectNormalPower = 4.0f;
static const float ReprojectAcceptance = 0.1f;

// Picks one of the 4 previous-frame pixels around the reprojected position, with probability given
// by its bilinear weight among the taps on the same surface. Unlike nearest-pixel reprojection this
// doesn't copy one reservoir into a block of pixels while the camera moves.
bool PickPreviousPixel(uint2 pixel, float refDepth, float3 refNormal, out int2 prevPixel)
{
	Texture2D<float2> motionTex = ResourceDescriptorHeap[TexIdMotion];
	Texture2D<float> depthPrev = ResourceDescriptorHeap[TexIdDepthPrev];
	Texture2D<float4> normalPrev = ResourceDescriptorHeap[TexIdNormalPrev];

	float2 motionPixels = motionTex.Load(int3(pixel * 2, 0)) + JitterDelta; // full-res pixels, current -> previous
	float2 prevPos = float2(pixel) + motionPixels * 0.5f;
	int2 base = int2(floor(prevPos));
	float2 f = prevPos - base;

	const int2 offsets[4] = { int2(0, 0), int2(1, 0), int2(0, 1), int2(1, 1) };
	const float bilinear[4] = { (1 - f.x) * (1 - f.y), f.x * (1 - f.y), (1 - f.x) * f.y, f.x * f.y };

	float weights[4];
	float totalWeight = 0;

	[unroll]
	for (int i = 0; i < 4; i++)
	{
		int2 tap = base + offsets[i];
		weights[i] = 0;
		if (any(tap < 0) || any(tap >= int2(ViewportSize)))
			continue;

		// GI texel p corresponds to full-res guide texel 2*p
		float prevDepth = depthPrev.Load(int3(tap * 2, 0));
		float3 prevNormal = normalPrev.Load(int3(tap * 2, 0)).rgb;
		float depthDiff = abs(refDepth - prevDepth) / max(refDepth, 1e-5f);
		float geometry = exp(-depthDiff / ReprojectDepthSigma) * pow(saturate(dot(refNormal, prevNormal)), ReprojectNormalPower);

		if (geometry >= ReprojectAcceptance)
		{
			weights[i] = bilinear[i];
			totalWeight += bilinear[i];
		}
	}

	prevPixel = base;
	if (totalWeight <= 0.0f)
		return false;

	float pick = RestirRandom(pixel, FrameCounter, 0x51edu) * totalWeight;

	[unroll]
	for (int j = 0; j < 4; j++)
	{
		if (weights[j] > 0.0f)
		{
			prevPixel = base + offsets[j];
			pick -= weights[j];
			if (pick < 0.0f)
				break;
		}
	}

	return true;
}

[numthreads(8, 8, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
	uint2 pixel = DTid.xy;
	if (any(pixel >= ViewportSize))
		return;

	uint pixelIndex = PixelIndex(pixel, ViewportSize);
	RWTexture2D<float4> Output = ResourceDescriptorHeap[ResIdOutput];

	float4 average = AccumulatedResults[pixelIndex].radianceOcclusion / float(max(1u, RayCount));

	float3 normal = LoadDeferredVrtNormal(pixel, ViewportSize, TexIdNormal);
	if (all(normal == float3(0, 0, 0)) || !RESTIR_ENABLED)
	{
		Reservoirs[pixelIndex] = DeferredVrtEmptyReservoir();
		Output[pixel] = average;
		return;
	}

	float depth = LoadDeferredVrtDepth(pixel, ViewportSize, TexIdDepth);
	// Same origin the rays were traced from
	float3 origin = ReconstructDeferredVrtWorldPosition(pixel, ViewportSize, depth, InvViewProjectionMatrix) + normal;

	// Current frame candidates (W holds their weight sum)
	DeferredVrtReservoir reservoir = Reservoirs[pixelIndex];
	float3 selectedRadiance = UnpackRadianceHalf3(reservoir.packedRadiance);
	float selectedCos = 0;
	float selectedTarget = 0;
	if (reservoir.sampleInfo != DEFERRED_VRT_RESERVOIR_EMPTY)
		selectedTarget = DeferredVrtTarget(selectedRadiance, DeferredVrtSampleDirection(reservoir, origin), normal, selectedCos);

	Texture2D<float> ageTex = ResourceDescriptorHeap[TexIdAge];
	float age = ageTex.Load(int3(pixel, 0));

	// Age is 0 when the reprojected surface is off-screen or geometrically different (disocclusion)
	int2 prevPixel;
	if (RESTIR_TEMPORAL_ENABLED && HistoryValid && age >= 0.5f && PickPreviousPixel(pixel, depth, normal, prevPixel))
	{
		DeferredVrtReservoir prev = PrevReservoirs[PixelIndex(uint2(prevPixel), ViewportSize)];

		// Valid history that found nothing still counts, otherwise dark history is ignored and biases brighter
		float prevM = min(prev.M, RestirTemporalMaxFrames * RayCount);

		if (prev.sampleInfo != DEFERRED_VRT_RESERVOIR_EMPTY && prev.W > 0.0f)
		{
			float3 prevDir = DeferredVrtSampleDirection(prev, origin);
			float3 prevRadiance = DeferredVrtRefreshRadiance(prev, prevDir, VoxelInfo, Sky, LinearSampler);
			float prevCos;
			float prevTarget = DeferredVrtTarget(prevRadiance, prevDir, normal, prevCos);

			float reuseTarget = RestirReuseTarget(prevTarget, UnpackSourceTarget(prev.packedRadiance));
			if (RestirStream(reservoir, reuseTarget * prev.W * prevM, RestirRandom(pixel, FrameCounter, 0x9e37u)))
			{
				reservoir.samplePos = prev.samplePos;
				reservoir.sampleInfo = prev.sampleInfo;
				selectedRadiance = prevRadiance;
				selectedCos = prevCos;
				selectedTarget = prevTarget;
			}
		}
		reservoir.M += prevM;
	}

	reservoir.W = selectedTarget > 0.0f ? reservoir.W / (reservoir.M * selectedTarget) : 0.0f;
	reservoir.packedRadiance = PackRadianceAndSourceTarget(selectedRadiance, selectedTarget);
	Reservoirs[pixelIndex] = reservoir;

	float3 radiance = selectedRadiance * (selectedCos / DeferredVrtPi) * reservoir.W;

	// Occlusion stays the plain ray average; resampling by luminance would bias it
	Output[pixel] = float4(radiance, average.a);
}
