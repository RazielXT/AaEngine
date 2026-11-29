/*
// Deterministic scalar random from 2D input using stable irrational constants.
float RandomFrom2D(float2 p)
{
	const float2 k = float2(
		23.14069263277926,
		2.665144142690225
	);
	return frac(cos(dot(p, k)) * 12345.6789);
}

float2 Random2DFrom2D(float2 p)
{
	float n = sin(dot(p, float2(41.0, 289.0)));
	return frac(float2(262144.0, 32768.0) * n);
}
*/

// Time-varying hash used for jitter/noise patterns in screen-space passes.
float RandomFrom2DTime(float2 p, float time)
{
	return frac(sin(dot(p + time * 0.000001, float2(12.9898, 78.233))) * 43758.5453);
}

float RandomFrom2D(float2 p)
{
	p = frac(p * float2(443.8975, 441.423) * 0.3183099);
	p += dot(p, p + 31.32);

	return frac(p.x * p.y + p.x);
}

float2 Random2DFrom2D(float2 p)
{
	p = frac(p * float2(443.8975, 441.423) * 0.3183099);
	p += dot(p, p + 31.32);

	return frac(float2(p.x * p.y + p.x, p.x * p.y + p.y));
}

// R2 low-discrepancy sequence (Roberts), evaluated in 0.32 fixed point so it stays exact for any index.
float2 R2Sequence(uint index)
{
	uint2 r = index * uint2(3242174889u, 2447445413u);
	return float2(r >> 8) * (1.0f / 16777216.0f);
}

// 2D sample for a pixel: spatially blue noise (two decorrelated taps of a scalar 128x128 blue-noise tile),
// temporally low-discrepancy (Cranley-Patterson rotation by the R2 sequence over frames).
// sampleIndex selects an independent stream per sample/ray within the same frame.
float2 AnimatedBlueNoise2D(Texture2D<float> blueNoise, uint2 pixel, uint sampleIndex, uint frame)
{
	const uint2 offsetX = uint2(17, 83) * (sampleIndex + 1);
	const uint2 offsetY = uint2(59, 31) * (sampleIndex + 1) + uint2(64, 64);

	float2 bn;
	bn.x = blueNoise.Load(int3((pixel + offsetX) & 127, 0));
	bn.y = blueNoise.Load(int3((pixel + offsetY) & 127, 0));

	return frac(bn + R2Sequence(frame));
}
