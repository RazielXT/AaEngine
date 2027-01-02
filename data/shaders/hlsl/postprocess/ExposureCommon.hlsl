// Adapted brightness is gamma encoded average of the linear scene.
// For reference, open daylight landscape is around 0.27 and under dense trees around 0.1.
static const float DarkBrightness = 0.05;
static const float DaylightBrightness = 0.5;

// 0 in daylight and brighter, 1 in dark places
float GetSceneDarkness(float adaptedBrightness)
{
	return 1 - smoothstep(DarkBrightness, DaylightBrightness, adaptedBrightness);
}
