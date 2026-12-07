#pragma once

#include "Utils/MathUtils.h"
#include <DirectXCollision.h>

using namespace DirectX;

class Camera
{
public:

	Camera();
	~Camera();

	void setOrthographicCamera(float width, float height, float nearZ, float farZ);
	void setPerspectiveCamera(float fov, float aspectRatio, float nearZ, float farZ);

	bool isOrthographic() const;

	XMMATRIX getProjectionMatrix() const;
	XMMATRIX getProjectionMatrixNoReverse() const;
	XMMATRIX getProjectionMatrixNoOffset() const;
	const XMMATRIX& getViewMatrix() const;
	XMMATRIX getViewProjectionMatrix() const;

	void updateMatrix();

	void move(Vector3 position);
	void setPosition(Vector3 position);
	void setInCameraRotation(Vector3& direction) const;
	Vector3 getCameraDirection() const;

	void yaw(float Yaw);
	void pitch(float Pitch);
	void roll(float Roll);
	void rotate(Vector3 axis, float angle);
	void resetRotation();
	float getYaw() const;
	float getPitch() const;
	void setYaw(float);
	void setPitch(float);

	void setDirection(Vector3 Direction);
	void lookAt(Vector3 target);

	Quaternion getOrientation() const;

	void lookTo(FXMVECTOR vEyePt, FXMVECTOR vLookatPt);
	void setOrthographicProjection(XMMATRIX);

	Vector3 getPosition() const;

	DirectX::BoundingFrustum prepareFrustum() const;
	DirectX::BoundingOrientedBox prepareOrientedBox() const;

	void extractFrustumPlanes(XMFLOAT4* planes) const;

	float getCameraZ() const;
	float getTanHalfFovH() const;

	void setPixelOffset(XMFLOAT2 offset, XMUINT2 viewportSize);
	void clearPixelOffset();

	// Change of the jitter between the previous and current setPixelOffset, in render pixels:
	// previous-frame pixel of a surface = current pixel + motion vector + getJitterDelta().
	// Motion vectors are jitter-free, so history stored in jittered screen space needs this.
	XMFLOAT2 getJitterDelta() const;

	void restoreYawPitchFromDirection();

	struct Params
	{
		float fov;
		float width;
		float height;

		float aspectRatio;
		float nearZ;
		float farZ;
	};
	const Params& getParams() const;

	const Vector3 Forward{ 0, 0, 1 };

private:

	Params params;

	bool dirty = true;
	float yaw_ = 0, pitch_ = 0, roll_ = 0;
	bool orthographic = false;
	float zProjection{};

	XMMATRIX view_m;
	XMMATRIX projection_m;
	XMMATRIX reversedProjection_m;
	XMMATRIX view_projection_m;
	Vector3 position;
	Vector3 direction;
	Vector3 upVector;

	Quaternion rotation;

	bool hasOffset = false;
	XMFLOAT2 m_PixelOffset;
	XMFLOAT2 m_PixelShift{};
	XMFLOAT2 m_JitterDelta{};
	XMMATRIX m_PixelOffsetMatrix;
	XMMATRIX m_PixelOffsetMatrixInv;
};
