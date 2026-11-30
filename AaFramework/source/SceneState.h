#pragma once

#include <string>

class ApplicationCore;
class Camera;

namespace SceneState
{
	struct Environment
	{
		float timeOfDay = 9.0f;
		float latitude = 0.0f;
		int dayOfYear = 172;
		float moonOrbitAngle = 180.0f;
		float moonOrbitTilt = 5.14f;
	};

	bool save(const std::string& path, ApplicationCore& app, const Camera& camera, const Environment& environment);
	bool load(const std::string& path, ApplicationCore& app, Camera& camera, Environment& environment);
}
