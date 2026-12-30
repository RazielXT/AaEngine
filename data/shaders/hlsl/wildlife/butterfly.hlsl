#include "hlsl/common/ResourceAccess.hlsl"
#include "hlsl/common/MotionVectors.hlsl"
#include "hlsl/common/ShaderOutputs.hlsl"

float4x4 ViewProjectionMatrix;
float4x4 PreviousWorldMatrix;
float4x4 WorldMatrix;
float3 MaterialColor;
uint TexIdDiffuse;
uint2 ViewportSize;
float Time;
float DeltaTime;
float FlapPhase;
float FlapSpeed;
uint Variation;

struct VSInput
{
	float4 position : POSITION;
	// normal.x is the wing side (-1 left, 1 right).
	float3 normal : NORMAL;
	float2 uv : TEXCOORD;
};

struct PSInput
{
	float4 position : SV_POSITION;
	float3 normal : NORMAL;
	float2 uv : TEXCOORD0;
	float4 previousPosition : TEXCOORD1;
	float4 currentPosition : TEXCOORD2;
};

float FlapAngle(float time)
{
	// Wings rise higher than they drop below the body plane.
	return 0.45 + 0.75 * sin(time * FlapSpeed + FlapPhase);
}

float4 Flap(float4 position, float angle)
{
	// Hinge both wings around the body axis; the body itself bobs against the stroke.
	const float span = abs(position.x);
	return float4(position.x * cos(angle), span * sin(angle) - 0.08 * sin(angle), position.z, 1);
}

static const float3 BUTTERFLY_TINT_TABLE[3] =
{
	float3(1, 0.5, 0.0), // Monarch orange
	float3(0.2, 0.5, 1), // Morpho cobalt
	float3(1.0, 0.2, 0.4), // Lavender / violet
};

PSInput VSMain(VSInput input)
{
	PSInput result;

	const float angle = FlapAngle(Time);
	const float4 worldPosition = mul(Flap(input.position, angle), WorldMatrix);
	result.position = mul(worldPosition, ViewProjectionMatrix);

	// Tilt toward up so wings stay lit from both sides.
	const float3 wingNormal = float3(-input.normal.x * sin(angle), cos(angle), 0);
	result.normal = normalize(mul(normalize(wingNormal + float3(0, 1, 0)), (float3x3)WorldMatrix));
	result.uv = input.uv;

	const float4 previousWorldPosition = mul(Flap(input.position, FlapAngle(Time - DeltaTime)), PreviousWorldMatrix);
	result.previousPosition = mul(previousWorldPosition, ViewProjectionMatrix);
	result.currentPosition = result.position;

	return result;
}

float3 ReplaceColor(float3 In, float3 From, float3 To, float Range, float Fuzziness)
{
	float Distance = distance(From, In);
	return lerp(To, In, saturate((Distance - Range) / max(Fuzziness, 1e-5)));
}

GBufferOutput PSMain(PSInput input)
{
	SamplerState sampler = GetDynamicMaterialSamplerLinear();
	float4 albedo = GetTexture2D(TexIdDiffuse).Sample(sampler, input.uv);
	if (albedo.a < 0.4)
		discard;

	GBufferOutput output;
	albedo.rgb = ReplaceColor(albedo.rgb, float3(0.6f, 0.5f, 0), BUTTERFLY_TINT_TABLE[Variation % 3], 0.2f, 0.3f);
	
	output.albedo = float4(albedo.rgb, 0);
	output.normals = float4(normalize(input.normal), 1);
	output.motionVectors = EncodeMotionVector(input.previousPosition, input.currentPosition, ViewportSize);
	return output;
}
