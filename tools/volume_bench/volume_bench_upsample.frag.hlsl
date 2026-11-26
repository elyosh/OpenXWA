/*
 * Scales the explosion image up to the output size, for tools/volume_bench.
 * Plain bilinear filtering: a real renderer would use the scene depth too.
 */

Texture2D<float4> g_image : register(t0, space2);
SamplerState g_linear : register(s0, space2);

cbuffer Upsample : register(b0, space3)
{
	/* x 1 / output width, y 1 / output height. */
	float4 texel;
};

float4 main(float4 position : SV_Position) : SV_Target0
{
	return g_image.SampleLevel(g_linear, position.xy * texel.xy, 0);
}
