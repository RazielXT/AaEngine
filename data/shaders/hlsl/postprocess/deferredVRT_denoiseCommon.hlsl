#pragma once

// Running mean over the first frames, then an exponential average with this window
// (1/50 matches the previous 0.98 steady-state history weight).
static const float MaxHistoryFrames = 50.0f;

// Effective sample count of the history: 'age+1' during the running mean, then the
// EMA equivalent (2 - a) / a once alpha bottoms out at 1/MaxHistoryFrames.
float HistorySampleCount(float age)
{
	return min(age + 1.0f, 2.0f * MaxHistoryFrames - 1.0f);
}

float GiLuminance(float3 rgb)
{
	return dot(rgb, float3(0.2126f, 0.7152f, 0.0722f));
}
