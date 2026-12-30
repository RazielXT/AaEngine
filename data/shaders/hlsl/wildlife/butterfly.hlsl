#include "hlsl/common/ResourceAccess.hlsl"
#include "hlsl/common/MotionVectors.hlsl"
#include "hlsl/common/ShaderOutputs.hlsl"

float4x4 ViewProjectionMatrix;
float3 MaterialColor;
uint TexIdDiffuse;
uint2 ViewportSize;
float Time;
float DeltaTime;

struct ButterflyInstance
{
	float4x4 worldMatrix;
	float4x4 previousWorldMatrix;
	float flapPhase;
	float flapSpeed;
	uint variation;
	float padding;
};

StructuredBuffer<ButterflyInstance> InstancingBuffer : register(t0);

struct VSInput
{
	float4 position : POSITION;
	// normal.x is the wing side (-1 left, 1 right).
	float3 normal : NORMAL;
	float2 uv : TEXCOORD;
	uint instanceId : SV_InstanceID;
};

struct PSInput
{
	float4 position : SV_POSITION;
	float3 normal : NORMAL;
	float2 uv : TEXCOORD0;
	float4 previousPosition : TEXCOORD1;
	float4 currentPosition : TEXCOORD2;
	nointerpolation uint variation : TEXCOORD3;
};

float FlapAngle(float time, float flapSpeed, float flapPhase)
{
	// Wings rise higher than they drop below the body plane.
	return 0.45 + 0.75 * sin(time * flapSpeed + flapPhase);
}

float4 Flap(float4 position, float angle)
{
	// Hinge both wings around the body axis; the body itself bobs against the stroke.
	const float span = abs(position.x);
	return float4(position.x * cos(angle), span * sin(angle) - 0.08 * sin(angle), position.z, 1);
}

static const float3 BUTTERFLY_TINT_TABLE[4] =
{
	float3(1, 0.5, 0.0), // Orange
	float3(0.2, 0.3, 1), // Blue
	float3(1.0, 0.2, 0.7), // Purple
	float3(0.75, 1.0, 0.0), // Yellow
};

PSInput VSMain(VSInput input)
{
	PSInput result;

	const ButterflyInstance instance = InstancingBuffer[input.instanceId];

	const float angle = FlapAngle(Time, instance.flapSpeed, instance.flapPhase);
	const float4 worldPosition = mul(Flap(input.position, angle), instance.worldMatrix);
	result.position = mul(worldPosition, ViewProjectionMatrix);

	// Tilt toward up so wings stay lit from both sides.
	const float3 wingNormal = float3(-input.normal.x * sin(angle), cos(angle), 0);
	result.normal = normalize(mul(normalize(wingNormal + float3(0, 1, 0)), (float3x3)instance.worldMatrix));
	result.uv = input.uv;

	const float4 previousWorldPosition = mul(Flap(input.position, FlapAngle(Time - DeltaTime, instance.flapSpeed, instance.flapPhase)), instance.previousWorldMatrix);
	result.previousPosition = mul(previousWorldPosition, ViewProjectionMatrix);
	result.currentPosition = result.position;
	result.variation = instance.variation;

	return result;
}

float3 ReplaceColor(
	float3 In,
	float3 From,
	float3 To,
	float  Range,
	float  Fuzziness,
	float  shadingKeep = 0.8f) // 0 = flat To, 1 = full original shading
{
	float dist = distance(From, In);
	float keepOriginal = saturate((dist - Range) / max(Fuzziness, 1e-5));

	// Preserve local brightness/relief instead of replacing with a flat constant
	float lumaIn   = max(dot(In,   float3(0.299, 0.587, 0.114)), 1e-4);
	float lumaFrom = max(dot(From, float3(0.299, 0.587, 0.114)), 1e-4);
	float shadeRatio = lerp(1.0, lumaIn / lumaFrom, shadingKeep);

	float3 shadedTo = To * shadeRatio;
	return lerp(shadedTo, In, keepOriginal);
}


GBufferOutput PSMain(PSInput input)
{
	SamplerState sampler = GetDynamicMaterialSamplerLinear();
	float4 albedo = GetTexture2D(TexIdDiffuse).Sample(sampler, input.uv);
	if (albedo.a < 0.4)
		discard;

	GBufferOutput output;
	albedo.rgb = ReplaceColor(albedo.rgb, float3(0.6f, 0.5f, 0), BUTTERFLY_TINT_TABLE[input.variation % 4], 0.2f, 0.3f);
	
	output.albedo = float4(albedo.rgb, 0);
	output.normals = float4(normalize(input.normal), 1);
	output.motionVectors = EncodeMotionVector(input.previousPosition, input.currentPosition, ViewportSize);
	return output;
}
