#include "Resources/DescriptorManager.h"
#include "directx/d3dx12.h"
#include "Resources/Textures/TextureResources.h"
#include <ranges>

static DescriptorManager* instance = nullptr;

DescriptorManager::DescriptorManager(ID3D12Device& d) : device(d)
{
	if (instance)
		throw std::exception("Duplicate ResourcesManager");

	instance = this;
}

DescriptorManager::~DescriptorManager()
{
	samplerHeap->Release();
	mainDescriptorHeap->Release();

	instance = nullptr;
}

DescriptorManager& DescriptorManager::get()
{
	return *instance;
}

void DescriptorManager::init(UINT maxDescriptors)
{
	D3D12_DESCRIPTOR_HEAP_DESC heapDesc = {};
	heapDesc.NumDescriptors = maxDescriptors;
	heapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
	heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
	HRESULT hr = device.CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&mainDescriptorHeap));
	if (FAILED(hr))
		return;

	mainDescriptorHeap->SetName(L"CBV_SRV_UAV");
}

UINT DescriptorManager::createTextureView(FileTexture& texture)
{
	if (texture.srvHandle.ptr)
		return texture.srvHeapIndex;

	auto desc = texture.texture->GetDesc();
	auto dimension = D3D12_SRV_DIMENSION_TEXTURE2D;
	if (desc.DepthOrArraySize == 6)
		dimension = D3D12_SRV_DIMENSION_TEXTURECUBE;

	auto index = createDescriptorIndex({ texture.name.c_str(), texture.texture.Get(), dimension });
	auto handle = CD3DX12_CPU_DESCRIPTOR_HANDLE(mainDescriptorHeap->GetCPUDescriptorHandleForHeapStart(), index
		, device.GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV));

	D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
	srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
	srvDesc.Format = desc.Format;
	srvDesc.ViewDimension = dimension;

	if (dimension == D3D12_SRV_DIMENSION_TEXTURECUBE)
	{
		srvDesc.TextureCube.MipLevels = -1;
	}

	else
	{
		srvDesc.Texture2D.MipLevels = -1;
	}

	device.CreateShaderResourceView(texture.texture.Get(), &srvDesc, handle);

	texture.srvHandle = CD3DX12_GPU_DESCRIPTOR_HANDLE(mainDescriptorHeap->GetGPUDescriptorHandleForHeapStart(), index
		, device.GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV));
	texture.srvHeapIndex = index;

	return texture.srvHeapIndex;
}

void DescriptorManager::removeTextureView(FileTexture& texture)
{
	if (texture.srvHandle.ptr)
	{
		removeDescriptorIndex(texture.srvHeapIndex);
		texture.srvHandle = {};
		texture.srvHeapIndex = 0;
	}
}

void DescriptorManager::createTextureView(GpuTextureResource& texture, UINT mipLevels)
{
	if (texture.view.srvHandle.ptr)
		return;

	auto index = createDescriptorIndex({ texture.name.c_str(), texture.texture.Get(), D3D12_SRV_DIMENSION_TEXTURE2D });
	auto handle = CD3DX12_CPU_DESCRIPTOR_HANDLE(mainDescriptorHeap->GetCPUDescriptorHandleForHeapStart(), index
		, device.GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV));

	D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
	srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;

	if (texture.depthOrArraySize > 1)
	{
		srvDesc.Texture2D.MipLevels = mipLevels;
		srvDesc.Texture2DArray.ArraySize = texture.depthOrArraySize;
		srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
	}
	else
	{
		srvDesc.Texture2D.MipLevels = mipLevels;
		srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
	}

	srvDesc.Format = texture.texture->GetDesc().Format;
	if (srvDesc.Format == DXGI_FORMAT_D32_FLOAT)
		srvDesc.Format = DXGI_FORMAT_R32_FLOAT;

	device.CreateShaderResourceView(texture.texture.Get(), &srvDesc, handle);

	texture.view.srvHandle = CD3DX12_GPU_DESCRIPTOR_HANDLE(mainDescriptorHeap->GetGPUDescriptorHandleForHeapStart(), index
		, device.GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV));

	texture.view.srvHeapIndex = index;
}

void DescriptorManager::createTextureView(RenderTargetTextures& rtt)
{
	for (auto& t : rtt.textures)
	{
		createTextureView(t, 1);
	}

	createTextureView(rtt.depth, 1);
}

void DescriptorManager::createTextureView(GpuTexture3D& texture, UINT mipLevels)
{
	if (texture.view.srvHandle.ptr)
		return;

	auto dimension = D3D12_SRV_DIMENSION_TEXTURE3D;
	auto index = createDescriptorIndex({ texture.name.c_str(), texture.texture.Get(), dimension });
	auto handle = CD3DX12_CPU_DESCRIPTOR_HANDLE(mainDescriptorHeap->GetCPUDescriptorHandleForHeapStart(), index
		, device.GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV));

	D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
	srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
	srvDesc.ViewDimension = dimension;
	srvDesc.Texture2D.MipLevels = mipLevels;
	srvDesc.Format = texture.texture->GetDesc().Format;
	device.CreateShaderResourceView(texture.texture.Get(), &srvDesc, handle);

	texture.view.srvHandle = CD3DX12_GPU_DESCRIPTOR_HANDLE(mainDescriptorHeap->GetGPUDescriptorHandleForHeapStart(), index
		, device.GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV));
	texture.view.srvHeapIndex = index;
	texture.view.handle = handle;
}

void DescriptorManager::createUAVView(GpuTexture3D& texture)
{
	auto mipLevels = texture.texture->GetDesc().MipLevels;
	texture.uav.resize(mipLevels);

	for (UINT mipLevel = 0; mipLevel < mipLevels; mipLevel++)
	{
		D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc = {};
		uavDesc.Format = texture.format;
		uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE3D;
		uavDesc.Texture3D.MipSlice = mipLevel;
		uavDesc.Texture3D.FirstWSlice = 0;
		uavDesc.Texture3D.WSize = -1;

		auto index = createDescriptorIndex({ texture.name.c_str(), texture.texture.Get(), D3D12_SRV_DIMENSION_BUFFER });
		auto cpuHandle = CD3DX12_CPU_DESCRIPTOR_HANDLE(mainDescriptorHeap->GetCPUDescriptorHandleForHeapStart(), index
			, device.GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV));

		device.CreateUnorderedAccessView(texture.texture.Get(), nullptr, &uavDesc, cpuHandle);

		texture.uav[mipLevel].handle = CD3DX12_GPU_DESCRIPTOR_HANDLE(mainDescriptorHeap->GetGPUDescriptorHandleForHeapStart(), index
			, device.GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV));

		texture.uav[mipLevel].heapIndex = index;

		if (mipLevel == 0)
		{
			texture.view.uavHandle = texture.uav[mipLevel].handle;
			texture.view.uavHeapIndex = index;
		}
	}
}

std::vector<ShaderTextureViewUAV> DescriptorManager::createUAVMips(GpuTextureResource& texture)
{
	auto mipLevels = texture.texture->GetDesc().MipLevels;
	std::vector<ShaderTextureViewUAV> uav(mipLevels);

	for (UINT mipLevel = 0; mipLevel < mipLevels; mipLevel++)
	{
		D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc = {};
		uavDesc.Format = texture.format;
		uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
		uavDesc.Texture2D.MipSlice = mipLevel;

		auto index = createDescriptorIndex({ texture.name.c_str(), texture.texture.Get(), D3D12_SRV_DIMENSION_BUFFER });
		auto cpuHandle = CD3DX12_CPU_DESCRIPTOR_HANDLE(mainDescriptorHeap->GetCPUDescriptorHandleForHeapStart(), index
			, device.GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV));

		device.CreateUnorderedAccessView(texture.texture.Get(), nullptr, &uavDesc, cpuHandle);

		uav[mipLevel].handle = CD3DX12_GPU_DESCRIPTOR_HANDLE(mainDescriptorHeap->GetGPUDescriptorHandleForHeapStart(), index
			, device.GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV));

		uav[mipLevel].heapIndex = index;
	}

	return uav;
}

UINT DescriptorManager::createUAVView(GpuTextureResource& texture)
{
	if (texture.view.uavHeapIndex)
		return texture.view.uavHeapIndex;

	const UINT mipLevel = 0;
	auto index = createDescriptorIndex({ texture.name.c_str(), texture.texture.Get(), D3D12_SRV_DIMENSION_BUFFER });

	D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc = {};
	uavDesc.ViewDimension = texture.depthOrArraySize == 1 ? D3D12_UAV_DIMENSION_TEXTURE2D : D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
	uavDesc.Format = texture.format;

	if (texture.depthOrArraySize == 1)
		uavDesc.Texture2D.MipSlice = mipLevel;
	else
	{
		uavDesc.Texture2DArray.MipSlice = mipLevel;
		uavDesc.Texture2DArray.ArraySize = texture.depthOrArraySize;
	}

	auto uavCpuHandle = CD3DX12_CPU_DESCRIPTOR_HANDLE(mainDescriptorHeap->GetCPUDescriptorHandleForHeapStart(), index
		, device.GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV));

	device.CreateUnorderedAccessView(texture.texture.Get(), nullptr, &uavDesc, uavCpuHandle);

	texture.view.uavHandle = CD3DX12_GPU_DESCRIPTOR_HANDLE(mainDescriptorHeap->GetGPUDescriptorHandleForHeapStart(), index
		, device.GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV));

	texture.view.uavHeapIndex = index;

	return index;
}

ShaderViewUAV DescriptorManager::createBufferView(ID3D12Resource* resource, UINT stride, UINT elements)
{
	auto index = createDescriptorIndex({ "Buffer", resource, D3D12_SRV_DIMENSION_BUFFER });

	D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
	srvDesc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
	srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
	srvDesc.Buffer.NumElements = elements;
	srvDesc.Buffer.StructureByteStride = stride;

	auto cpuHandle = CD3DX12_CPU_DESCRIPTOR_HANDLE(mainDescriptorHeap->GetCPUDescriptorHandleForHeapStart(), index
		, device.GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV));

	device.CreateShaderResourceView(resource, &srvDesc, cpuHandle);

	auto gpuHandle = CD3DX12_GPU_DESCRIPTOR_HANDLE(mainDescriptorHeap->GetGPUDescriptorHandleForHeapStart(), index
		, device.GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV));

	return { gpuHandle, index };
}

UINT DescriptorManager::nextDescriptor(UINT offset, D3D12_SRV_DIMENSION d) const
{
	offset = std::min(offset, (UINT)descriptorsInfo.size());

	for (auto pos = offset + 1; descriptorsInfo.size() > pos; pos++)
		if (descriptorsInfo[pos].dimension == d)
			return pos;

	return offset;
}

UINT DescriptorManager::previousDescriptor(UINT offset, D3D12_SRV_DIMENSION d) const
{
	offset = std::min(offset, (UINT)descriptorsInfo.size());

	for (auto pos = offset; pos > 0; pos--)
		if (descriptorsInfo[pos - 1].dimension == d)
			return pos - 1;

	return offset;
}

static bool matchesDimension(D3D12_SRV_DIMENSION d, std::initializer_list<D3D12_SRV_DIMENSION> dims)
{
	for (auto dim : dims)
		if (d == dim)
			return true;
	return false;
}

UINT DescriptorManager::nextDescriptor(UINT offset, std::initializer_list<D3D12_SRV_DIMENSION> dims) const
{
	offset = std::min(offset, (UINT)descriptorsInfo.size());

	for (auto pos = offset + 1; descriptorsInfo.size() > pos; pos++)
		if (matchesDimension(descriptorsInfo[pos].dimension, dims))
			return pos;

	return offset;
}

UINT DescriptorManager::previousDescriptor(UINT offset, std::initializer_list<D3D12_SRV_DIMENSION> dims) const
{
	offset = std::min(offset, (UINT)descriptorsInfo.size());

	for (auto pos = offset; pos > 0; pos--)
		if (matchesDimension(descriptorsInfo[pos - 1].dimension, dims))
			return pos - 1;

	return offset;
}

const DescriptorManager::DescriptorInfo* DescriptorManager::getDescriptor(UINT idx) const
{
	if (descriptorsInfo.size() <= idx)
		return nullptr;

	return &descriptorsInfo[idx];
}

std::vector<DescriptorManager::DescriptorInfo> DescriptorManager::getDescriptors(D3D12_SRV_DIMENSION filter) const
{
	std::vector<DescriptorInfo> result;
	for (UINT i = 0; i < descriptorsInfo.size(); i++)
	{
		if (descriptorsInfo[i].dimension == filter && descriptorsInfo[i].name)
			result.emplace_back(descriptorsInfo[i]).index = i;
	}
	return result;
}

std::vector<DescriptorManager::DescriptorInfo> DescriptorManager::getDescriptors(std::initializer_list<D3D12_SRV_DIMENSION> filters) const
{
	std::vector<DescriptorInfo> result;
	for (UINT i = 0; i < descriptorsInfo.size(); i++)
	{
		if (descriptorsInfo[i].name && matchesDimension(descriptorsInfo[i].dimension, filters))
			result.emplace_back(descriptorsInfo[i]).index = i;
	}
	return result;
}

void DescriptorManager::removeTextureView(GpuTextureResource& texture)
{
	removeDescriptorIndex(texture.view.srvHeapIndex);
	texture.view.srvHandle = {};
	texture.view.srvHeapIndex = {};
}

void DescriptorManager::removeTextureView(RenderTargetTextures& rtt)
{
	removeTextureView(rtt.depth);

	for (auto& texture : rtt.textures | std::ranges::views::reverse)
	{
		removeTextureView(texture);
	}
}

void DescriptorManager::removeUAV(GpuTextureResource& texture)
{
	removeDescriptorIndex(texture.view.uavHeapIndex);
	texture.view.uavHandle = {};
	texture.view.uavHeapIndex = {};
}

void DescriptorManager::removeUAV(const std::vector<ShaderTextureViewUAV>& uav)
{
	for (auto& u : uav)
		removeDescriptorIndex(u.heapIndex);
}

void DescriptorManager::removeUAV(const ShaderViewUAV& uav)
{
	removeDescriptorIndex(uav.heapIndex);
}

void DescriptorManager::removeDescriptorIndex(UINT index)
{
	if (!index)
		return;

	descriptorsInfo[index] = {};
	firstFreeDescriptor = std::min(firstFreeDescriptor, index);

	while (index + 1 == currentDescriptorCount && descriptorsInfo[index].dimension == D3D12_SRV_DIMENSION_UNKNOWN)
	{
		currentDescriptorCount--;
		index--;
		descriptorsInfo.pop_back();
	}
}

UINT DescriptorManager::createDescriptorIndex(const DescriptorInfo& info)
{
	auto r = firstFreeDescriptor;

	if (firstFreeDescriptor == currentDescriptorCount)
	{
		descriptorsInfo.push_back(info);
		firstFreeDescriptor = ++currentDescriptorCount;
		return r;
	}

	descriptorsInfo[r] = info;

	for (UINT i = firstFreeDescriptor + 1; i <= currentDescriptorCount; i++)
	{
		if (i == currentDescriptorCount || descriptorsInfo[i].dimension == D3D12_SRV_DIMENSION_UNKNOWN)
		{
			firstFreeDescriptor = i;
			break;
		}
	}

	return r;
}

void DescriptorManager::initializeSamplers(float MipLODBias)
{
	if (!samplerHeap)
	{
		D3D12_DESCRIPTOR_HEAP_DESC samplerHeapDesc = {};
		samplerHeapDesc.NumDescriptors = 2;
		samplerHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
		samplerHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
		auto hr = device.CreateDescriptorHeap(&samplerHeapDesc, IID_PPV_ARGS(&samplerHeap));
		if (FAILED(hr))
			return;

		samplerHeap->SetName(L"SAMPLERS");
	}

	int index = 0;
	auto descSize = device.GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
	auto descStart = samplerHeap->GetCPUDescriptorHandleForHeapStart();

	//Anisotropic
	{
		D3D12_SAMPLER_DESC samplerDesc = {};
		samplerDesc.Filter = D3D12_FILTER_ANISOTROPIC;
		samplerDesc.AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
		samplerDesc.AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
		samplerDesc.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
		samplerDesc.MipLODBias = MipLODBias;
		samplerDesc.MaxAnisotropy = 8;
		samplerDesc.MinLOD = 0.0f;
		samplerDesc.MaxLOD = D3D12_FLOAT32_MAX;

		auto handle = CD3DX12_CPU_DESCRIPTOR_HANDLE(descStart, index++, descSize);

		device.CreateSampler(&samplerDesc, handle);
	}
	//Linear
	{
		D3D12_SAMPLER_DESC samplerDesc = {};
		samplerDesc.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
		samplerDesc.AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
		samplerDesc.AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
		samplerDesc.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
		samplerDesc.MipLODBias = MipLODBias;
		samplerDesc.MinLOD = 0.0f;
		samplerDesc.MaxLOD = D3D12_FLOAT32_MAX;

		auto handle = CD3DX12_CPU_DESCRIPTOR_HANDLE(descStart, index++, descSize);

		device.CreateSampler(&samplerDesc, handle);
	}
}
