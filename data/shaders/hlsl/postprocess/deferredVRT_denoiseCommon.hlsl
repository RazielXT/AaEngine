#pragma once

// ReSTIR GI switches (deferredVRT_restirTemporalCS). VRT_RESTIR 0 outputs the plain per-frame ray average.
#define VRT_RESTIR 1
#define VRT_RESTIR_TEMPORAL 1
#define VRT_RESTIR_SPATIAL 1

// Reservoir history cap in frames. Output of a reused sample stays correlated for about this many
// frames, so lower values decorrelate faster for the long-term accumulation, higher values reuse more.
static const float RestirTemporalMaxFrames = 6.0f;

// Running mean over the first frames, then an exponential average with this window
// (1/50 matches the previous 0.98 steady-state history weight).
static const float MaxHistoryFrames = 50.0f;

// Effective sample count of the history: 'age+1' during the running mean, then the
// EMA equivalent (2 - a) / a once alpha bottoms out at 1/MaxHistoryFrames.
float HistorySampleCount(float age)
{
	return min(age + 1.0f, 2.0f * MaxHistoryFrames - 1.0f);
}

// Number of consecutive frames sharing (correlated) ReSTIR samples. Per-frame variance of the
// output is already reduced by this factor, so independent samples in history are count / correlation.
float HistoryCorrelationFrames(float age)
{
#if VRT_RESTIR && VRT_RESTIR_TEMPORAL
	return min(age + 1.0f, RestirTemporalMaxFrames);
#else
	return 1.0f;
#endif
}

float GiLuminance(float3 rgb)
{
	return dot(rgb, float3(0.2126f, 0.7152f, 0.0722f));
}
