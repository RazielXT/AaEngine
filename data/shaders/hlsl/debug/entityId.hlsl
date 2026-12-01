#include "hlsl/common/ShaderOutputs.hlsl"
#include "hlsl/common/Skinning.hlsl"

float4x4 WorldMatrix;
float4x4 ViewProjectionMatrix;
uint EntityId;

#ifdef INSTANCED
uint ResIdIdsBuffer;
uint HasInstanceIds;
uint InstanceIdsOffset;
StructuredBuffer<float4x4> InstancingBuffer : register(t0);
#endif

struct VS_INPUT
{
    float4 position : POSITION;
    float4 normal : NORMAL;
#ifdef INSTANCED
	uint instanceID : SV_InstanceID;
#endif
#ifdef SKINNED
	SKINNING_VS_INPUT
#endif
};

struct VS_OUTPUT
{
    float4 position : SV_POSITION;
    float4 normal : TEXCOORD2;
	float4 worldPosition : TEXCOORD1;
#ifdef INSTANCED
	nointerpolation uint entityId : TEXCOORD0;
#endif
};

VS_OUTPUT VSMain(VS_INPUT Input)
{
    VS_OUTPUT Output;

#ifdef INSTANCED
	Output.worldPosition = mul(Input.position, InstancingBuffer[Input.instanceID]);
	
	Output.entityId = EntityId;
	if (HasInstanceIds)
	{
		StructuredBuffer<uint> idsBuffer = ResourceDescriptorHeap[ResIdIdsBuffer];
		Output.entityId = idsBuffer[InstanceIdsOffset + Input.instanceID];
	}
	Output.normal = float4(normalize(mul(Input.normal.xyz, (float3x3)InstancingBuffer[Input.instanceID])), 0);
#elif defined(SKINNED)
	float4x4 skin = GetSkinMatrix(Input.boneIndices, Input.boneWeights);
	Output.worldPosition = mul(mul(Input.position, skin), WorldMatrix);
	Output.normal = float4(mul(Input.normal.xyz, (float3x3)skin), 0);
#else
	Output.worldPosition = mul(Input.position, WorldMatrix);
	Output.normal = Input.normal;
#endif

    Output.position = mul(Output.worldPosition, ViewProjectionMatrix);

    return Output;
}

EntityIdOutput PSMain(VS_OUTPUT input)
{
	EntityIdOutput output;

#ifdef INSTANCED		
	uint entityId = input.entityId;
#else
	uint entityId =  EntityId;
#endif

	output.id = uint4(entityId, 0, 0, 0);
	output.position = float4(input.worldPosition.xyz, 0);
	output.normal = float4(input.normal.xyz, 0);
	return output;
}
