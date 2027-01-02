#include "Resources/Shader/ShaderConstantsProvider.h"
#include "Resources/Animation/SkinningBuffer.h"
#include "Scene/RenderQueue.h"
#include "Scene/RenderObject.h"

ShaderConstantsProvider::ShaderConstantsProvider(const FrameParameters& p, const RenderObjectsVisibilityData& i, const Camera& c, const Camera& mc, const GpuTexture2D& target) : info(i), camera(c), mainCamera(mc), params(p)
{
	inverseViewportSize = { 1.f / target.width, 1.f / target.height };
	viewportSize = { target.width, target.height };
}

ShaderConstantsProvider::ShaderConstantsProvider(const FrameParameters& p, const RenderObjectsVisibilityData& i, const Camera& c, const RenderTargetTexturesView& targets) : info(i), camera(c), mainCamera(c), params(p)
{
	inverseViewportSize = { 1.f / targets.width, 1.f / targets.height };
	viewportSize = { targets.width, targets.height };
}

ShaderConstantsProvider::ShaderConstantsProvider(const FrameParameters& params, const RenderObjectsVisibilityData& info, const Camera& camera, const GpuTexture2D& target) :
	ShaderConstantsProvider(params, info, camera, camera, target)
{
}

XMMATRIX ShaderConstantsProvider::getWorldMatrix() const
{
	return entity->getWorldMatrix();
}

XMMATRIX ShaderConstantsProvider::getPreviousWorldMatrix() const
{
	return entity->getPreviousWorldMatrix();
}

XMMATRIX ShaderConstantsProvider::getViewProjectionMatrix() const
{
	return camera.getViewProjectionMatrix();
}

XMMATRIX ShaderConstantsProvider::getViewMatrix() const
{
	return camera.getViewMatrix();
}

XMMATRIX ShaderConstantsProvider::getProjectionMatrix() const
{
	return camera.getProjectionMatrixNoOffset();
}

XMMATRIX ShaderConstantsProvider::getInverseViewProjectionMatrix() const
{
	return XMMatrixInverse(nullptr, getViewProjectionMatrix());
}

XMMATRIX ShaderConstantsProvider::getInverseViewMatrix() const
{
	return XMMatrixInverse(nullptr, camera.getViewMatrix());
}

XMMATRIX ShaderConstantsProvider::getInverseProjectionMatrix() const
{
	return XMMatrixInverse(nullptr, camera.getProjectionMatrix());
}

XMFLOAT3 ShaderConstantsProvider::getWorldPosition() const
{
	return entity->getPosition();
}

XMFLOAT3 ShaderConstantsProvider::getCameraPosition() const
{
	return camera.getPosition();
}

DirectX::XMFLOAT3 ShaderConstantsProvider::getCameraDirection() const
{
	return camera.getCameraDirection();
}

DirectX::XMFLOAT3 ShaderConstantsProvider::getMainCameraPosition() const
{
	return mainCamera.getPosition();
}

DirectX::XMFLOAT3 ShaderConstantsProvider::getMainCameraDirection() const
{
	return mainCamera.getCameraDirection();
}

D3D12_GPU_VIRTUAL_ADDRESS ShaderConstantsProvider::getGeometryBuffer() const
{
	if (viewId && entity->geometry.viewVariants)
	{
		if (auto v = entity->geometry.viewVariants->at(viewId))
			return v->geometryCustomBuffer;
	}

	return entity->geometry.geometryCustomBuffer;
}

D3D12_GPU_VIRTUAL_ADDRESS ShaderConstantsProvider::getGeometryRedirectBuffer() const
{
	if (viewId && entity->geometry.viewVariants)
	{
		if (auto v = entity->geometry.viewVariants->at(viewId))
			return v->geometryRedirectBuffer;
	}
	return entity->geometry.geometryRedirectBuffer;
}

D3D12_GPU_VIRTUAL_ADDRESS ShaderConstantsProvider::getBonesBuffer() const
{
	if (entity->skinning)
		return entity->skinning->getCurrent(params.frameIndex);

	return ShaderDataBuffers::get().GetIdentityBonesBuffer();
}

D3D12_GPU_VIRTUAL_ADDRESS ShaderConstantsProvider::getGeometryRangesBuffer() const
{
	return entity->geometry.getGeometry(viewId).geometryRangesBuffer;
}

D3D12_GPU_VIRTUAL_ADDRESS ShaderConstantsProvider::getPreviousBonesBuffer() const
{
	if (entity->skinning)
		return entity->skinning->getPrevious(params.frameIndex);

	return ShaderDataBuffers::get().GetIdentityBonesBuffer();
}
