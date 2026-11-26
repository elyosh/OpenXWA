/*
 * Writes an explosion's light volume for one frame, for tools/volume_bench:
 * the sun's light reaching each cell through the smoke, times the smoke's
 * albedo, plus an ambient light. The volume covers the box of the frame's
 * density. Each cell marches toward the sun through a coarse level of the
 * density, and stops once the light is nearly gone.
 */

Texture3D<float2> g_density : register(t0, space0);
SamplerState g_density_sampler : register(s0, space0);
RWTexture3D<unorm float4> g_light : register(u0, space1);

cbuffer Light : register(b0, space2)
{
	/* The box of the frame's density, in texture coordinates. */
	float4 density_min;
	float4 density_max;
	/* xyz one step toward the sun in texture coordinates, w the most steps. */
	float4 sun_step;
	/* x the extinction of one step per unit of stored density, y the density's
	 * level of detail, z the volume's size in cells, w the ambient light. */
	float4 params;
	/* rgb the sun's colour times the albedo. */
	float4 sun;
};

[numthreads(4, 4, 4)] void main(uint3 id : SV_DispatchThreadID)
{
	uint res = (uint)params.z;
	if (id.x >= res || id.y >= res || id.z >= res)
		return;
	float3 p = lerp(density_min.xyz, density_max.xyz, (float3(id) + 0.5) / params.z);
	float tau = 0.0;
	int steps = (int)sun_step.w;
	[loop]
	for (int i = 1; i <= steps; ++i) {
		float3 q = p + sun_step.xyz * i;
		if (any(q < 0.0) || any(q > 1.0))
			break;
		tau += g_density.SampleLevel(g_density_sampler, q, params.y).x * params.x;
		if (tau > 6.0)
			break;
	}
	g_light[id] = float4(sun.rgb * exp(-tau) + params.w, 1.0);
}
