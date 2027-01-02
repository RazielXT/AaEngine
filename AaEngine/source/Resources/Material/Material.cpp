#include "Resources/Material/Material.h"
#include <dxcapi.h>
#include <d3d12shader.h>
#include <ranges>
#include "Scene/Camera.h"
#include "Scene/RenderEntity.h"
#include "Resources/Shader/ShaderLibrary.h"
#include "Resources/Textures/TextureResources.h"
#include "Utils/Logger.h"
#include <sstream>
#include <functional>
#include <CommonStates.h>
#include "Utils/StringUtils.h"
#include "Resources/GraphicsResources.h"
#include "directx/d3dx12.h"
#include "App/Directories.h"

MaterialBase::MaterialBase(ID3D12Device& d, const MaterialRef& matRef) : device(d), ref(matRef)
{
}

MaterialBase::~MaterialBase()
{
	for (const auto& s : pipelineStates)
	{
		if (s.pipeline)
			s.pipeline->Release();
	}

	if (rootSignature)
		rootSignature->Release();
}

void MaterialBase::Load(ShaderLibrary& shaderLib)
{
	if (rootSignature)
		return;

	for (auto type : ShaderTypes())
	{
		if (auto& shaderName = ref.pipeline.shaders[type]; !shaderName.empty())
		{
			if (shaders[type] = shaderLib.getShader(shaderName, type))
				info.add(*shaders[type], type);
		}
	}

	info.finish();

	rootSignature = info.createRootSignature(device, as_wstring(ref.name).c_str(), ref.resources.samplers);
}

void MaterialBase::BindSignature(ID3D12GraphicsCommandList* commandList) const
{
	commandList->SetGraphicsRootSignature(rootSignature);
}

ID3D12RootSignature* MaterialBase::GetSignature() const
{
	return rootSignature;
}

std::size_t HashInputLayout(const std::vector<D3D12_INPUT_ELEMENT_DESC>& layout, const std::vector<DXGI_FORMAT>& target, D3D12_COMPARISON_FUNC comparisonFunc)
{
	std::size_t seed = 0;
	for (const auto& element : layout)
	{
		std::hash<std::string> hashString;
		seed ^= hashString(element.SemanticName) + 0x9e3779b9 + (seed << 6) + (seed >> 2);

		std::hash<std::uint32_t> hashUint32;
 		seed ^= hashUint32(element.SemanticIndex) + 0x9e3779b9 + (seed << 6) + (seed >> 2);
// 		seed ^= hashUint32(element.Format) + 0x9e3779b9 + (seed << 6) + (seed >> 2);
// 		seed ^= hashUint32(element.AlignedByteOffset) + 0x9e3779b9 + (seed << 6) + (seed >> 2);
	}
	for (const auto& t : target)
	{
		seed ^= t + (seed << 6) + (seed >> 2);
	}
	seed ^= comparisonFunc * 0x9e3779b9 + (seed << 6) + (seed >> 2);

	return seed;
}

ID3D12PipelineState* MaterialBase::GetPipelineState(const std::vector<D3D12_INPUT_ELEMENT_DESC>& layout, const std::vector<DXGI_FORMAT>& target, MaterialTechnique technique)
{
	TechniqueProperties props;
	props.comparisonFunc = technique != MaterialTechnique::DepthShadowmap ? D3D12_COMPARISON_FUNC_GREATER_EQUAL : D3D12_COMPARISON_FUNC_LESS_EQUAL;
	props.slopeScaledDepthBias = technique == MaterialTechnique::DepthShadowmap ? 1.0f : ref.pipeline.slopeScaledDepthBias;

	//if (technique == MaterialTechnique::Depth)
	//	props.DepthBias = -100;

	auto layoutHash = HashInputLayout(layout, target, props.comparisonFunc);

	for (const auto& s : pipelineStates)
	{
		if (s.hashId == layoutHash)
			return s.pipeline;
	}

	auto pipelineState = CreatePipelineState(layout, target, props);

	pipelineStates.emplace_back(layoutHash, layout, target, props, pipelineState);

	return pipelineState;
}

template<typename T>
static void fillPipelineStateDesc(T& psoDesc, const MaterialRef& ref, const MaterialBase::TechniqueProperties& technique, const std::vector<DXGI_FORMAT>& target, const SignatureInfo& info)
{
	psoDesc.RasterizerState = CD3DX12_RASTERIZER_DESC(D3D12_DEFAULT);
	psoDesc.RasterizerState.CullMode = ref.pipeline.culling;
	psoDesc.RasterizerState.FillMode = ref.pipeline.fill;
	psoDesc.RasterizerState.DepthBias = ref.pipeline.depthBias;
	psoDesc.RasterizerState.SlopeScaledDepthBias = technique.slopeScaledDepthBias;
	psoDesc.RasterizerState.ConservativeRaster = ref.pipeline.conservativeRasterization;

	psoDesc.RasterizerState.DepthBias += technique.DepthBias;

	psoDesc.BlendState = CD3DX12_BLEND_DESC(D3D12_DEFAULT);
	psoDesc.SampleMask = UINT_MAX;
	psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
	if (target.empty())
	{
		psoDesc.NumRenderTargets = 0;
		psoDesc.RTVFormats[0] = DXGI_FORMAT_UNKNOWN;
	}
	else
	{
		psoDesc.NumRenderTargets = info.textureTargets;

		for (size_t i = 0; i < target.size(); i++)
			psoDesc.RTVFormats[i] = target[i];
	}
	psoDesc.SampleDesc.Count = 1;

	psoDesc.DSVFormat = DXGI_FORMAT_D32_FLOAT;
	psoDesc.DepthStencilState = CD3DX12_DEPTH_STENCIL_DESC(D3D12_DEFAULT);
	psoDesc.DepthStencilState.DepthFunc = technique.comparisonFunc;

	if (!ref.pipeline.depth.check)
	{
		psoDesc.DepthStencilState.DepthEnable = ref.pipeline.depth.check;
		psoDesc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_NONE;
		psoDesc.DSVFormat = DXGI_FORMAT_UNKNOWN;
	}
	if (!ref.pipeline.depth.write)
		psoDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;

	if (ref.pipeline.blend.alphaBlend)
		psoDesc.BlendState = CommonStates::NonPremultiplied;
}

ID3D12PipelineState* MaterialBase::CreatePipelineState(const std::vector<D3D12_INPUT_ELEMENT_DESC>& layout, const std::vector<DXGI_FORMAT>& target, const TechniqueProperties& technique)
{
	if (!shaders[ShaderType::Pixel] && !target.empty())
		Logger::logError("Missing PS " + ref.name);

	if (shaders[ShaderType::Mesh])
		return CreatePipelineStateMS(target, technique);

	D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc = {};
	psoDesc.InputLayout = { layout.empty() ? nullptr : layout.data(), (UINT)layout.size() };
	psoDesc.pRootSignature = rootSignature;
	if (shaders[ShaderType::Vertex])
		psoDesc.VS = { shaders[ShaderType::Vertex]->blob->GetBufferPointer(), shaders[ShaderType::Vertex]->blob->GetBufferSize() };
	if (shaders[ShaderType::Geometry])
		psoDesc.GS = { shaders[ShaderType::Geometry]->blob->GetBufferPointer(), shaders[ShaderType::Geometry]->blob->GetBufferSize() };
	if (shaders[ShaderType::Pixel])
		psoDesc.PS = { shaders[ShaderType::Pixel]->blob->GetBufferPointer(), shaders[ShaderType::Pixel]->blob->GetBufferSize() };
	
	fillPipelineStateDesc(psoDesc, ref, technique, target, info);

	ID3D12PipelineState* pipelineState{};
	auto hr = device.CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&pipelineState));
	if (FAILED(hr) || !pipelineState) {
		Logger::logErrorD3D("Failed CreateGraphicsPipelineState", hr);
	}

	return pipelineState;
}

ID3D12PipelineState* MaterialBase::CreatePipelineStateMS(const std::vector<DXGI_FORMAT>& target, const TechniqueProperties& technique)
{
	D3DX12_MESH_SHADER_PIPELINE_STATE_DESC psoDesc = {};
	psoDesc.pRootSignature = rootSignature;
	if (shaders[ShaderType::Amplification])
		psoDesc.AS = { shaders[ShaderType::Amplification]->blob->GetBufferPointer(), shaders[ShaderType::Amplification]->blob->GetBufferSize() };
	if (shaders[ShaderType::Mesh])
		psoDesc.MS = { shaders[ShaderType::Mesh]->blob->GetBufferPointer(), shaders[ShaderType::Mesh]->blob->GetBufferSize() };
	if (shaders[ShaderType::Pixel])
		psoDesc.PS = { shaders[ShaderType::Pixel]->blob->GetBufferPointer(), shaders[ShaderType::Pixel]->blob->GetBufferSize() };

	fillPipelineStateDesc(psoDesc, ref, technique, target, info);

	auto psoStream = CD3DX12_PIPELINE_MESH_STATE_STREAM(psoDesc);
	D3D12_PIPELINE_STATE_STREAM_DESC streamDesc;
	streamDesc.pPipelineStateSubobjectStream = &psoStream;
	streamDesc.SizeInBytes = sizeof(psoStream);

	ComPtr<ID3D12Device2> device2;
	HRESULT hr2 = device.QueryInterface(IID_PPV_ARGS(&device2));

	ID3D12PipelineState* pipelineState{};
	auto hr = device2->CreatePipelineState(&streamDesc, IID_PPV_ARGS(&pipelineState));
	if (FAILED(hr)) {
		Logger::logErrorD3D("Failed CreatePipelineState", hr);
	}

	return pipelineState;
}

AssignedMaterial* MaterialBase::GetAssignedMaterial(MaterialInstance* instance, const std::vector<D3D12_INPUT_ELEMENT_DESC>& layout, const std::vector<DXGI_FORMAT>& target, MaterialTechnique technique)
{
	auto& mats = assignedMaterials[instance];

	auto pipeline = GetPipelineState(layout, target, technique);

	for (auto& m : mats)
	{
		if (*m == pipeline)
			return m.get();
	}

	auto newMat = std::make_unique<AssignedMaterial>(*instance, pipeline);
	newMat->origin = instance;
	auto ptr = newMat.get();
	mats.emplace_back(std::move(newMat));

	return ptr;
}

void MaterialBase::ReloadPipeline(ShaderLibrary& shaderLib)
{
	if (rootSignature)
	{
		rootSignature->Release();
		rootSignature = nullptr;
		info = {};
	}

	Load(shaderLib);

	std::map<void*, ID3D12PipelineState*> oldMapping;

	for (auto& s : pipelineStates)
	{
		auto newPipeline = CreatePipelineState(s.layout, s.target, s.properties);
		oldMapping[s.pipeline] = newPipeline;
		s.pipeline->Release();
		s.pipeline = newPipeline;
	}

	for (auto& [instance, materials] : assignedMaterials)
	{
		for (auto& material : materials)
		{
			material->pipelineState = oldMapping[material->pipelineState];
		}
	}
}

bool MaterialBase::ContainsShader(const LoadedShader* shader) const
{
	for (auto s : shaders.data)
	{
		if (s == shader)
			return true;
	}

	return false;
}

std::unique_ptr<MaterialInstance> MaterialBase::CreateMaterialInstance(const MaterialRef& childRef, GraphicsResources& resources, ResourceUploadBatch& batch)
{
	Load(resources.shaders);

	auto instance = std::make_unique<MaterialInstance>(*this, childRef);
	CreateResourcesData(*instance, resources, batch);

	return std::move(instance);
}

const char* MaterialBase::GetTechniqueOverride(MaterialTechnique technique) const
{
	const auto& m = ref.techniqueMaterial[int(technique)];

	return m ? m->c_str() : nullptr;
}

const MaterialDefaultParams& MaterialBase::GetDefaultParams() const
{
	return ref.resources.defaultParams;
}

bool MaterialBase::GetParameterDefault(const std::string& name, float* output) const
{
	for (auto& [n, values] : ref.resources.defaultParams)
	{
		if (n == name)
		{
			memcpy(output, values.data(), values.size() * sizeof(float));
			return true;
		}
	}

	return false;
}

static void SetDefaultParameters(ResourcesInfo& resources, const MaterialRef& ref)
{
	auto& data = resources.rootBuffer.defaultData;

	for (const auto& [n, values] : ref.resources.defaultParams)
	{
		for (const auto& p : resources.params)
		{
			if (p.name == n)
			{
				memcpy(&data[p.offset], values.data(), p.size);
				break;
			}
		}
	}
}

void MaterialBase::ReloadMaterialInstance(MaterialInstance& instance, GraphicsResources& resources)
{
	if (!instance.resources)
		instance.resources = std::make_shared<ResourcesInfo>();

	info.createResourcesData(*instance.resources, resources);

	if (info.rootBuffer)
	{
		auto& buffer = instance.resources->rootBuffer;
		SetDefaultParameters(*instance.resources, ref);
		SetDefaultParameters(*instance.resources, instance.ref);
	}

	UINT texSlot = 0;
	for (const auto& t : instance.ref.resources.textures)
	{
		if (!t.file.empty())
		{
			auto texture = resources.textures.getFile(t.file);
			instance.SetTexture(*texture, texSlot);
		}
		else if (!t.id.empty())
		{
			if (auto texture = resources.textures.getNamedTexture(t.id))
			{
				instance.SetTexture(*texture, texSlot);
			}
		}
		texSlot++;
	}
}

void MaterialBase::CreateResourcesData(MaterialInstance& instance, GraphicsResources& resources, ResourceUploadBatch& batch) const
{
	if (!instance.resources)
		instance.resources = std::make_shared<ResourcesInfo>();

	info.createResourcesData(*instance.resources, resources);

	if (info.rootBuffer)
	{
		auto& buffer = instance.resources->rootBuffer;
		SetDefaultParameters(*instance.resources, ref);
		SetDefaultParameters(*instance.resources, instance.ref);
	}

	UINT texSlot = 0;
	for (const auto& t : instance.ref.resources.textures)
	{
		if (!t.file.empty())
		{
			auto texture = resources.textures.loadFile(device, batch, t.file, { .forceSrgb = t.forceSrgb });
			resources.descriptors.createTextureView(*texture);

			instance.SetTexture(*texture, texSlot);
		}
		else if (!t.id.empty())
		{
			if (auto texture = resources.textures.getNamedTexture(t.id))
			{
				instance.SetTexture(*texture, texSlot);
			}
		}
		texSlot++;
	}
}

MaterialInstance::MaterialInstance(MaterialBase& matBase, const MaterialRef& matRef) : base(matBase), ref(matRef)
{
}

MaterialInstance::~MaterialInstance()
{

}

AssignedMaterial* MaterialInstance::Assign(const std::vector<D3D12_INPUT_ELEMENT_DESC>& layout, const std::vector<DXGI_FORMAT>& target, MaterialTechnique technique)
{
	return base.GetAssignedMaterial(this, layout, target, technique);
}

const MaterialBase* MaterialInstance::GetBase() const
{
	return &base;
}

const char* MaterialInstance::GetTechniqueOverride(MaterialTechnique technique) const
{
	const auto& m = ref.techniqueMaterial[int(technique)];

	if (m)
		return m->c_str();

	if (auto m = base.GetTechniqueOverride(technique))
		return m;

	if (technique == MaterialTechnique::Depth || technique == MaterialTechnique::DepthShadowmap)
	{
		if (!ref.pipeline.depth.write)
			return "";

		if (HasSkinning())
			return ref.pipeline.culling == D3D12_CULL_MODE_NONE ? "DepthSkinnedCullNone" : "DepthSkinned";

		return HasInstancing() ? "DepthInstancing" : (ref.pipeline.culling == D3D12_CULL_MODE_NONE ? "DepthCullNone" : "Depth");
	}
	else if (technique == MaterialTechnique::Voxelize)
	{
		if (HasSkinning())
			return "";

		return HasInstancing() ? "VoxelizeInstancing" : "Voxelize";
	}
	else if (technique == MaterialTechnique::EntityId)
	{
		if (HasSkinning())
			return ref.pipeline.culling == D3D12_CULL_MODE_NONE ? "EntityIdSkinnedCullNone" : "EntityIdSkinned";

		return HasInstancing() ? "EntityIdInstancing" : (ref.pipeline.culling == D3D12_CULL_MODE_NONE ? "EntityIdCullNone" : "EntityId");
	}

	return nullptr;
}

bool MaterialInstance::HasSkinning() const
{
	for (auto& r : resources->buffers)
	{
		if (r.type == GpuBufferType::Bones)
			return true;
	}
	return false;
}

bool MaterialInstance::HasInstancing() const
{
	for (auto& r : resources->buffers)
	{
		if (r.type == GpuBufferType::Instancing)
			return true;
	}
	return false;
}

bool MaterialInstance::IsTransparent() const
{
	return ref.pipeline.blend.alphaBlend;
}

void MaterialInstance::SetTexture(ShaderTextureView& texture, UINT slot)
{
	if (slot >= resources->textures.size())
		return;

	auto& t = resources->textures[slot];
	t.texture = &texture;

	if (t.rootIndex == BindlessTextureIndex)
		UpdateBindlessTexture(t);
}

void MaterialInstance::SetTexture(ShaderTextureView& texture, const std::string& name)
{
	for (UINT slot = 0; const auto& t : ref.resources.textures)
	{
		if (t.id == name)
			SetTexture(texture, slot);

		slot++;
	}
}

ShaderTextureView* MaterialInstance::GetTexture(UINT slot) const
{
	return resources->textures[slot].texture;
}

void MaterialInstance::SetUAV(ID3D12Resource* uav, UINT slot)
{
	auto& u = resources->uavs[slot];
	u.uav = uav;
}

void MaterialInstance::SetGpuBuffer(const std::string& name, StructuredBufferData* data)
{
	for (auto& b : resources->buffers)
	{
		if (b.type == GpuBufferType::GpuMemory && b.name == name)
		{
			b.data.gpuMemory = { data };
			return;
		}
	}
}

std::unique_ptr<MaterialPropertiesOverride> MaterialInstance::CreateParameterOverride(const MaterialPropertiesOverrideDescription& description) const
{
	auto output = std::make_unique<MaterialPropertiesOverride>();

	if (base.info.rootBuffer)
	{
		for (auto& d : description.params)
		{
			AppendParameterOverride(*output, d.name, d.value, d.sizeBytes, d.viewId);
		}
	}

	return output->params.empty() ? nullptr : std::move(output);
}

void MaterialInstance::AppendParameterOverride(MaterialPropertiesOverride& output, const std::string& name, const void* value, size_t sizeBytes, RenderViewId viewId) const
{
	for (const auto& p : base.info.rootBuffer->info.Params)
	{
		if (p.Name == name)
		{
			auto& param = output.params.emplace_back();
			param.offsetFloats = p.StartOffset / sizeof(float);
			param.sizeBytes = sizeBytes;
			param.viewId = viewId;
			memcpy(output.params.back().value, value, param.sizeBytes);
			break;
		}
	}
}

void MaterialInstance::AppendParameterOverride(MaterialPropertiesOverride& output, const std::string& name, MaterialInstance& source, float defaultValue, RenderViewId viewId) const
{
	for (auto& p : base.info.rootBuffer->info.Params)
	{
		if (p.Name == name)
		{
			for (auto& o : output.params)
			{
				if (o.offsetFloats == (p.StartOffset / sizeof(float)))
					return;
			}

			auto& param = output.params.emplace_back();
			param.offsetFloats = p.StartOffset / sizeof(float);
			param.sizeBytes = p.Size;
			param.viewId = viewId;

			if (!source.GetParameter(name, param.value))
			{
				for (auto& d : param.value)
					d = defaultValue;
			}

			break;
		}
	}
}

void MaterialInstance::ApplyParametersOverride(const MaterialPropertiesOverride& data, MaterialDataStorage& output, RenderViewId viewId) const
{
	for (auto& p : data.params)
	{
		if (p.viewId && p.viewId != viewId)
			continue;

		memcpy(output.rootParams.data() + p.offsetFloats, p.value, p.sizeBytes);
	}
}

void MaterialInstance::SetParameter(const std::string& name, const void* value, size_t count)
{
	SetParameter(name, resources->rootBuffer.defaultData.data(), value, count);
}

void MaterialInstance::SetParameter(const std::string& name, float* output, const void* value, size_t count) const
{
	if (base.info.rootBuffer)
	{
		for (const auto& p : base.info.rootBuffer->info.Params)
		{
			if (p.Name == name)
			{
				memcpy(output + p.StartOffset / sizeof(float), value, count * sizeof(float));
				break;
			}
		}
	}
}

void MaterialInstance::SetParameter(ResourcesInfo::AutoParam type, const void* value, size_t count)
{
	for (auto p : resources->objectAutoParams)
	{
		if (p.type == type)
		{
			memcpy(&resources->rootBuffer.defaultData[p.bufferOffset], value, count * sizeof(float));
			return;
		}
	}
}

void MaterialInstance::SetParameter(ResourcesInfo::AutoParam type, const void* value, size_t count, MaterialDataStorage& data)
{
	for (auto p : resources->objectAutoParams)
	{
		if (p.type == type)
		{
			memcpy(&data.rootParams[p.bufferOffset], value, count * sizeof(float));
			return;
		}
	}
}

void MaterialInstance::SetParameter(ParamId id, const void* value)
{
	for (auto& p : resources->params)
	{
		if (p.id == id)
		{
			memcpy(&resources->rootBuffer.defaultData[p.offset], value, p.size);
			return;
		}
	}
}

void MaterialInstance::SetParameter(ParamId id, const void* value, MaterialDataStorage& data)
{
	for (auto& p : resources->params)
	{
		if (p.id == id)
		{
			memcpy(&data.rootParams[p.offset], value, p.size);
			return;
		}
	}
}

const std::vector<ResourcesInfo::ParamInfo>& MaterialInstance::GetParamsBuffer() const
{
	return resources->params;
}

bool MaterialInstance::GetParameter(const std::string& name, float* output) const
{
	if (base.info.rootBuffer)
	{
		for (auto& p : base.info.rootBuffer->info.Params)
		{
			if (p.Name == name)
			{
				memcpy(output, resources->rootBuffer.defaultData.data() + p.StartOffset / sizeof(float), p.Size);
				return true;
			}
		}
	}

	return base.GetParameterDefault(name, output);
}

void MaterialInstance::LoadMaterialConstants(MaterialDataStorage& data) const
{
	data.rootParams = resources->rootBuffer.defaultData;
}

void MaterialInstance::UpdatePerFrame(MaterialDataStorage& data, const ShaderConstantsProvider& info)
{
	for (auto p : resources->frameAutoParams)
	{
		if (p.type == ResourcesInfo::AutoParam::TIME)
			data.rootParams[p.bufferOffset] = info.params.time;
		else if (p.type == ResourcesInfo::AutoParam::DELTA_TIME)
			data.rootParams[p.bufferOffset] = info.params.timeDelta;
		else if (p.type == ResourcesInfo::AutoParam::FRAME_COUNTER)
			*(UINT*)&data.rootParams[p.bufferOffset] = info.params.frameCounter;
		else if (p.type == ResourcesInfo::AutoParam::SUN_DIRECTION)
			*(DirectX::XMFLOAT3*)&data.rootParams[p.bufferOffset] = info.params.sky.SunDirection;
		else if (p.type == ResourcesInfo::AutoParam::SUN_COLOR)
			*(DirectX::XMFLOAT3*)&data.rootParams[p.bufferOffset] = info.params.sky.SunColor;
		else if (p.type == ResourcesInfo::AutoParam::SHADOW_MAP_SIZE)
			data.rootParams[p.bufferOffset] = info.params.sky.ShadowMapSize;
		else if (p.type == ResourcesInfo::AutoParam::SHADOW_MAP_SIZE_INV)
			data.rootParams[p.bufferOffset] = info.params.sky.ShadowMapSizeInv;
		else if (p.type == ResourcesInfo::AutoParam::VIEWPORT_SIZE_INV)
		{
			data.rootParams[p.bufferOffset] = info.inverseViewportSize.x;
			data.rootParams[p.bufferOffset + 1] = info.inverseViewportSize.y;
		}
		else if (p.type == ResourcesInfo::AutoParam::VIEWPORT_SIZE)
			*(DirectX::XMUINT2*)&data.rootParams[p.bufferOffset] = info.viewportSize;
		else if (p.type == ResourcesInfo::AutoParam::CAMERA_POSITION)
			*(DirectX::XMFLOAT3*)&data.rootParams[p.bufferOffset] = info.getMainCameraPosition();
		else if (p.type == ResourcesInfo::AutoParam::CAMERA_DIRECTION)
			*(DirectX::XMFLOAT3*)&data.rootParams[p.bufferOffset] = info.getMainCameraDirection();
		else if (p.type == ResourcesInfo::AutoParam::VIEW_CAMERA_POSITION)
			*(DirectX::XMFLOAT3*)&data.rootParams[p.bufferOffset] = info.getCameraPosition();
		else if (p.type == ResourcesInfo::AutoParam::VIEW_CAMERA_DIRECTION)
			*(DirectX::XMFLOAT3*)&data.rootParams[p.bufferOffset] = info.getCameraDirection();
		else if (p.type == ResourcesInfo::AutoParam::VP_MATRIX)
			XMStoreFloat4x4((DirectX::XMFLOAT4X4*)&data.rootParams[p.bufferOffset], XMMatrixTranspose(info.getViewProjectionMatrix()));
		else if (p.type == ResourcesInfo::AutoParam::VIEW_MATRIX)
			XMStoreFloat4x4((DirectX::XMFLOAT4X4*)&data.rootParams[p.bufferOffset], XMMatrixTranspose(info.getViewMatrix()));
		else if (p.type == ResourcesInfo::AutoParam::PROJ_MATRIX)
			XMStoreFloat4x4((DirectX::XMFLOAT4X4*)&data.rootParams[p.bufferOffset], XMMatrixTranspose(info.getProjectionMatrix()));
		else if (p.type == ResourcesInfo::AutoParam::INV_VP_MATRIX)
			XMStoreFloat4x4((DirectX::XMFLOAT4X4*)&data.rootParams[p.bufferOffset], XMMatrixTranspose(info.getInverseViewProjectionMatrix()));
		else if (p.type == ResourcesInfo::AutoParam::INV_VIEW_MATRIX)
			XMStoreFloat4x4((DirectX::XMFLOAT4X4*)&data.rootParams[p.bufferOffset], XMMatrixTranspose(info.getInverseViewMatrix()));
		else if (p.type == ResourcesInfo::AutoParam::INV_PROJ_MATRIX)
			XMStoreFloat4x4((DirectX::XMFLOAT4X4*)&data.rootParams[p.bufferOffset], XMMatrixTranspose(info.getInverseProjectionMatrix()));
		else if (p.type == ResourcesInfo::AutoParam::WVP_MATRIX)
			XMStoreFloat4x4((DirectX::XMFLOAT4X4*)&data.rootParams[p.bufferOffset], XMMatrixMultiplyTranspose(info.getWorldMatrix(), info.getViewProjectionMatrix()));
		else if (p.type == ResourcesInfo::AutoParam::Z_MAGIC)
			data.rootParams[p.bufferOffset] = info.camera.getCameraZ();
	}

	//TODO: just when texture descriptor changes
	{
		for (UINT i = resources->boundTexturesCount; i < resources->textures.size(); i++)
		{
			if (auto& t = resources->textures[i]; t.texture)
			{
				//UpdateBindlessTexture(t);

				auto& param = resources->resourceAutoParams[t.autoParamIdx];
				*(UINT*)&data.rootParams[param.bufferOffset] = t.texture->srvHeapIndex;
			}
		}
	}
}

void MaterialInstance::UpdatePerObject(MaterialDataStorage& data, const ShaderConstantsProvider& info)
{
	for (auto p : resources->objectAutoParams)
	{
		if (p.type == ResourcesInfo::AutoParam::WORLD_MATRIX)
			XMStoreFloat4x4((DirectX::XMFLOAT4X4*)&data.rootParams[p.bufferOffset], XMMatrixTranspose(info.getWorldMatrix()));
		else if (p.type == ResourcesInfo::AutoParam::INV_WORLD_MATRIX)
			XMStoreFloat4x4((DirectX::XMFLOAT4X4*)&data.rootParams[p.bufferOffset], XMMatrixTranspose(XMMatrixInverse(nullptr, info.getWorldMatrix())));
		else if (p.type == ResourcesInfo::AutoParam::PREV_WORLD_MATRIX)
			XMStoreFloat4x4((DirectX::XMFLOAT4X4*)&data.rootParams[p.bufferOffset], XMMatrixTranspose(info.getPreviousWorldMatrix()));
		else if (p.type == ResourcesInfo::AutoParam::WORLD_POSITION)
			*(DirectX::XMFLOAT3*)&data.rootParams[p.bufferOffset] = info.getWorldPosition();
	}
}

void MaterialInstance::UpdateBindlessTexture(const ResourcesInfo::Texture& texture)
{
	auto& param = resources->resourceAutoParams[texture.autoParamIdx];

	auto& buff = resources->rootBuffer.defaultData;
	*(UINT*)&buff[param.bufferOffset] = texture.texture->srvHeapIndex;
}

void MaterialInstance::BindTextures(ID3D12GraphicsCommandList* commandList)
{
	for (UINT i = 0; i < resources->boundTexturesCount; i++)
	{
		auto& t = resources->textures[i];
		commandList->SetGraphicsRootDescriptorTable(t.rootIndex, t.texture->srvHandle);
	}

	for (auto& uav : resources->uavs)
		commandList->SetGraphicsRootUnorderedAccessView(uav.rootIndex, uav.uav->GetGPUVirtualAddress());
}

void MaterialInstance::BindConstants(ID3D12GraphicsCommandList* commandList, const MaterialDataStorage& data, const ShaderConstantsProvider& constants)
{
	if (data.rootParams.size())
		commandList->SetGraphicsRoot32BitConstants(resources->rootBuffer.rootIndex, data.rootParams.size(), data.rootParams.data(), 0);

	for (auto& b : resources->buffers)
	{
		if (b.type == GpuBufferType::Instancing || b.type == GpuBufferType::Geometry)
			commandList->SetGraphicsRootShaderResourceView(b.rootIndex, constants.getGeometryBuffer());
		else if (b.type == GpuBufferType::Redirect)
			commandList->SetGraphicsRootShaderResourceView(b.rootIndex, constants.getGeometryRedirectBuffer());
		else if (b.type == GpuBufferType::GeometryRanges)
			commandList->SetGraphicsRootShaderResourceView(b.rootIndex, constants.getGeometryRangesBuffer());
		else if (b.type == GpuBufferType::Bones)
			commandList->SetGraphicsRootShaderResourceView(b.rootIndex, constants.getBonesBuffer());
		else if (b.type == GpuBufferType::PreviousBones)
			commandList->SetGraphicsRootShaderResourceView(b.rootIndex, constants.getPreviousBonesBuffer());
		else if (b.type == GpuBufferType::CBuffer)
			commandList->SetGraphicsRootConstantBufferView(b.rootIndex, b.data.cbuffer.data[constants.params.frameIndex]->GpuAddress());
		else if (b.type == GpuBufferType::GpuMemory)
			commandList->SetGraphicsRootShaderResourceView(b.rootIndex, b.data.gpuMemory.data->addr);
	}
}

void AssignedMaterial::BindPipeline(ID3D12GraphicsCommandList* commandList)
{
	commandList->SetPipelineState(pipelineState);
}
