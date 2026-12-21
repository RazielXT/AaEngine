#include "hlsl/postprocess/PostProcessCommon.hlsl"
#include "hlsl/common/ResourceAccess.hlsl"

float4x4 InvCloudShadowMatrix;
float4x4 PreviousCloudShadowMatrix;
float CoverageBlend;
uint TexIdCurrentCoverage;
uint TexIdPreviousCoverage;
float2 ViewportSizeInverse;

SamplerState LinearBorderSampler : register(s0);

float blurredCoverage(uint textureId, float2 uv)
{
	float coverage = 0;
	[unroll]
	for (int y = -1; y <= 1; ++y)
	{
		[unroll]
		for (int x = -1; x <= 1; ++x)
		{
			float weight = (x == 0 ? 2 : 1) * (y == 0 ? 2 : 1);
			coverage += weight * GetTexture2D(textureId).SampleLevel(LinearBorderSampler, uv + float2(x, y) * ViewportSizeInverse, 0).r;
		}
	}
	return coverage / 16;
}

float PSMain(VS_OUTPUT input) : SV_TARGET
{
	float current = blurredCoverage(TexIdCurrentCoverage, input.TexCoord);
	if (CoverageBlend >= 1)
		return current;

	// Align the captures' shadow footprints on the ground before interpolating.
	float2 clipXY = input.TexCoord * float2(2, -2) + float2(-1, 1);
	float4 nearPosition = mul(float4(clipXY, 1, 1), InvCloudShadowMatrix);
	float4 farPosition = mul(float4(clipXY, 0, 1), InvCloudShadowMatrix);
	float3 origin = nearPosition.xyz / nearPosition.w;
	float3 direction = farPosition.xyz / farPosition.w - origin;
	float3 groundPosition = origin - direction * (origin.y / direction.y);
	float4 previousPosition = mul(float4(groundPosition, 1), PreviousCloudShadowMatrix);
	float2 previousUV = previousPosition.xy / previousPosition.w * float2(0.5, -0.5) + 0.5;
	float previous = blurredCoverage(TexIdPreviousCoverage, previousUV);
	return lerp(previous, current, saturate(CoverageBlend));
}
