#pragma once

// GBuffer pixel shader output - written by all material/object passes.
struct GBufferOutput
{
	float4 albedo        : SV_Target0;
	float4 normals       : SV_Target1;
	float4 motionVectors : SV_Target2;
};

// Entity-id query pixel shader output - written by id-pass material variants.
struct EntityIdOutput
{
	uint4  id       : SV_Target0;
	float4 position : SV_Target1;
	float4 normal   : SV_Target2;
};

// GBuffer normals.w (R16 SNORM, 15 usable positive bits) packs screen space reflection params:
// 7 bits of inverted reflectivity and 8 bits of roughness. Inverted so the default w = 1 means not reflective.
float EncodeSurfaceReflection(float reflectivity, float roughness)
{
	uint inverseReflectivity = 127 - uint(round(saturate(reflectivity) * 127));
	uint roughnessBits = uint(round(saturate(roughness) * 255));
	return float(inverseReflectivity * 256 + roughnessBits) / 32767.0f;
}

void DecodeSurfaceReflection(float packed, out float reflectivity, out float roughness)
{
	uint bits = uint(round(saturate(packed) * 32767));
	reflectivity = 1 - (bits >> 8) / 127.0f;
	roughness = (bits & 255) / 255.0f;
}
