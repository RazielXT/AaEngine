#include "Resources/Animation/SkinningBuffer.h"
#include "Resources/Model/VertexBufferModelGarbageCollector.h"
#include <algorithm>
#include <cstring>
#include <directx/d3dx12.h>

SkinningBuffer::SkinningBuffer(ID3D12Device& device, uint32_t bones) : boneCount(std::min(bones, MaxBones))
{
	constexpr UINT alignment = D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT;
	const UINT paletteSize = boneCount * sizeof(DirectX::XMFLOAT4X4);
	regionSize = (paletteSize * 2 + alignment - 1) & ~(alignment - 1);

	auto heap = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD);
	auto desc = CD3DX12_RESOURCE_DESC::Buffer(UINT64(regionSize) * FrameCount);
	device.CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&buffer));
	buffer->SetName(L"SkinningBuffer");

	D3D12_RANGE readRange{};
	buffer->Map(0, &readRange, reinterpret_cast<void**>(&mapped));

	DirectX::XMFLOAT4X4 identity;
	DirectX::XMStoreFloat4x4(&identity, DirectX::XMMatrixIdentity());
	current.assign(boneCount, identity);
	previous = current;

	for (UINT frame = 0; frame < FrameCount; frame++)
	{
		memcpy(mapped + frame * regionSize, current.data(), paletteSize);
		memcpy(mapped + frame * regionSize + paletteSize, previous.data(), paletteSize);
	}
}

SkinningBuffer::~SkinningBuffer()
{
	// The GPU may still read this buffer for frames in flight.
	VertexBufferModelGarbageCollector::Get().enqueue(buffer.Detach());
}

void SkinningBuffer::write(const std::vector<DirectX::SimpleMath::Matrix>& palette, UINT frameIndex)
{
	std::swap(previous, current);

	const auto count = std::min<size_t>(palette.size(), boneCount);
	for (size_t i = 0; i < count; i++)
		DirectX::XMStoreFloat4x4(&current[i], DirectX::XMMatrixTranspose(palette[i]));

	const UINT paletteSize = boneCount * sizeof(DirectX::XMFLOAT4X4);
	auto* region = mapped + frameIndex * regionSize;
	memcpy(region, current.data(), paletteSize);
	memcpy(region + paletteSize, previous.data(), paletteSize);
}

D3D12_GPU_VIRTUAL_ADDRESS SkinningBuffer::getCurrent(UINT frameIndex) const
{
	return buffer->GetGPUVirtualAddress() + UINT64(frameIndex) * regionSize;
}

D3D12_GPU_VIRTUAL_ADDRESS SkinningBuffer::getPrevious(UINT frameIndex) const
{
	return getCurrent(frameIndex) + boneCount * sizeof(DirectX::XMFLOAT4X4);
}
