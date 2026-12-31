#ifndef TRIPLANAR_HLSL
#define TRIPLANAR_HLSL

#include "hlsl/common/ResourceAccess.hlsl"

float3 GetTriplanarBlendWeights(float3 worldNormal)
{
	float3 blendWeights = abs(worldNormal.xyz);
	// Tighten up the blending zone:
	blendWeights = (blendWeights - 0.2) * 7;
	blendWeights = max(blendWeights, 0);
	blendWeights /= (blendWeights.x + blendWeights.y + blendWeights.z).xxx;
	return blendWeights;
}

float4 SampleTriplanar(uint texId, SamplerState sampler, float3 worldPos, float3 worldNormal, float scale)
{
	float3 blendWeights = GetTriplanarBlendWeights(worldNormal);

	float2 uvX = worldPos.zy * scale;
	float2 uvY = worldPos.xz * scale;
	float2 uvZ = worldPos.xy * scale;

	float4 col1 = GetTexture2D(texId).Sample(sampler, uvX);
	float4 col2 = GetTexture2D(texId).Sample(sampler, uvY);
	float4 col3 = GetTexture2D(texId).Sample(sampler, uvZ);

	return col1 * blendWeights.x + col2 * blendWeights.y + col3 * blendWeights.z;
}

float4 SampleTriplanarGrad(uint texId, SamplerState sampler, float3 worldPos, float3 blendWeights, float scale, float3 positionDx, float3 positionDy)
{
	Texture2D<float4> tex = GetTexture2D(texId);
	float4 result = 0;

	if (blendWeights.x > 0.0)
		result += tex.SampleGrad(sampler, worldPos.zy * scale, positionDx.zy * scale, positionDy.zy * scale) * blendWeights.x;
	if (blendWeights.y > 0.0)
		result += tex.SampleGrad(sampler, worldPos.xz * scale, positionDx.xz * scale, positionDy.xz * scale) * blendWeights.y;
	if (blendWeights.z > 0.0)
		result += tex.SampleGrad(sampler, worldPos.xy * scale, positionDx.xy * scale, positionDy.xy * scale) * blendWeights.z;

	return result;
}

float3 SampleTriplanarNormalGrad(uint texId, SamplerState sampler, float3 worldPos, float3 worldNormal, float3 blendWeights, float scale, float3 positionDx, float3 positionDy)
{
	Texture2D<float4> tex = GetTexture2D(texId);
	float3 result = 0;

	if (blendWeights.x > 0.0)
	{
		float3 tnormalX = tex.SampleGrad(sampler, worldPos.zy * scale, positionDx.zy * scale, positionDy.zy * scale).rgb * 2 - 1;
		tnormalX = float3(tnormalX.xy + worldNormal.zy, worldNormal.x);
		result += tnormalX.zyx * blendWeights.x;
	}
	if (blendWeights.y > 0.0)
	{
		float3 tnormalY = tex.SampleGrad(sampler, worldPos.xz * scale, positionDx.xz * scale, positionDy.xz * scale).rgb * 2 - 1;
		tnormalY = float3(tnormalY.xy + worldNormal.xz, worldNormal.y);
		result += tnormalY.xzy * blendWeights.y;
	}
	if (blendWeights.z > 0.0)
	{
		float3 tnormalZ = tex.SampleGrad(sampler, worldPos.xy * scale, positionDx.xy * scale, positionDy.xy * scale).rgb * 2 - 1;
		tnormalZ = float3(tnormalZ.xy + worldNormal.xy, worldNormal.z);
		result += tnormalZ.xyz * blendWeights.z;
	}

	return normalize(result);
}

float3 SampleTriplanarNormal(uint texId, SamplerState sampler, float3 worldPos, float3 worldNormal, float scale)
{
	float3 blendWeights = GetTriplanarBlendWeights(worldNormal);

	float2 uvX = worldPos.zy * scale;
	float2 uvY = worldPos.xz * scale;
	float2 uvZ = worldPos.xy * scale;

	// Tangent space normal maps
	float3 tnormalX = GetTexture2D(texId).Sample(sampler, uvX).rgb * 2 - 1;
	float3 tnormalY = GetTexture2D(texId).Sample(sampler, uvY).rgb * 2 - 1;
	float3 tnormalZ = GetTexture2D(texId).Sample(sampler, uvZ).rgb * 2 - 1;

	// Swizzle world normals into tangent space and apply UDN blend.
	// These should get normalized, but it's very a minor visual
	// difference to skip it until after the blend.
	tnormalX = float3(tnormalX.xy + worldNormal.zy, worldNormal.x);
	tnormalY = float3(tnormalY.xy + worldNormal.xz, worldNormal.y);
	tnormalZ = float3(tnormalZ.xy + worldNormal.xy, worldNormal.z);

	// Swizzle tangent normals to match world orientation and triblend
	return normalize(
		tnormalX.zyx * blendWeights.x +
		tnormalY.xzy * blendWeights.y +
		tnormalZ.xyz * blendWeights.z
	);
}

#endif
