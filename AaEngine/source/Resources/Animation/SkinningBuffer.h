#pragma once

#include "Utils/Directx.h"
#include <SimpleMath.h>
#include <vector>

// Per-entity bone matrices, with one region per frame in flight holding the current and previous palette.
class SkinningBuffer
{
public:

	static constexpr uint32_t MaxBones = 256;

	SkinningBuffer(ID3D12Device& device, uint32_t boneCount);
	~SkinningBuffer();

	SkinningBuffer(const SkinningBuffer&) = delete;
	SkinningBuffer& operator=(const SkinningBuffer&) = delete;

	// The previous palette of this frame is the palette written by the preceding call.
	void write(const std::vector<DirectX::SimpleMath::Matrix>& palette, UINT frameIndex);

	D3D12_GPU_VIRTUAL_ADDRESS getCurrent(UINT frameIndex) const;
	D3D12_GPU_VIRTUAL_ADDRESS getPrevious(UINT frameIndex) const;

private:

	ComPtr<ID3D12Resource> buffer;
	uint8_t* mapped{};
	uint32_t boneCount{};
	UINT regionSize{};
	std::vector<DirectX::XMFLOAT4X4> current;
	std::vector<DirectX::XMFLOAT4X4> previous;
};
