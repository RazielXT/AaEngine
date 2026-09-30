#include "hlsl/common/ResourceAccess.hlsl"
#include "hlsl/common/Skinning.hlsl"

float4x4 WorldMatrix;
float4x4 ViewProjectionMatrix;

#ifdef ALPHA_TEST
uint TexIdDiffuse;
#endif

#ifdef INSTANCED
StructuredBuffer<float4x4> InstancingBuffer : register(t0);
#endif

struct VS_INPUT
{
	float4 position : POSITION;
#ifdef INSTANCED
	uint instanceID : SV_InstanceID;
#endif

#ifdef ALPHA_TEST
	float2 uv : TEXCOORD;
#endif
#ifdef SKINNED
	SKINNING_VS_INPUT
#endif
};

struct VS_OUTPUT
{
	float4 position : SV_POSITION;
#ifdef ALPHA_TEST
	float2 uv : TEXCOORD;
#endif
};

VS_OUTPUT VSMain(VS_INPUT Input)
{
	VS_OUTPUT Output;

#ifdef INSTANCED
	float4 worldPosition = mul(Input.position, InstancingBuffer[Input.instanceID]);
#elif defined(SKINNED)
	float4 worldPosition = mul(mul(Input.position, GetSkinMatrix(Input.boneIndices, Input.boneWeights)), WorldMatrix);
#else
	float4 worldPosition = mul(Input.position, WorldMatrix);
#endif

	Output.position = mul(worldPosition, ViewProjectionMatrix);

#ifdef ALPHA_TEST
	Output.uv = Input.uv;
#endif

	return Output;
}

#ifdef ALPHA_TEST

void PSMain(VS_OUTPUT input)
{
	SamplerState sampler = GetDynamicMaterialSamplerLinear();
	float4 albedo = GetTexture2D(TexIdDiffuse).Sample(sampler, input.uv);

	if (albedo.a < 0.4) discard;
}
#endif