/*
 * Writes an explosion's light volume for one frame, for the game version of
 * the volume (volume_game.frag): per cell, the glow of the fire on the smoke
 * (rgb) and the optical depth toward the light (a).
 *
 * The light volume is laid out along the light: its third axis is the
 * light's direction of travel, and each axis covers the box of the frame's
 * density as seen along it.
 * Each thread walks one column from the side facing the light and adds up
 * the optical depth as it goes, so every cell costs one read of the density,
 * whatever the volume's size.
 *
 * The optical depth is all the march needs from the light: the fitted
 * lighting is a function of it and of the angle between the ray and the
 * light, kept in a small table (g_light_lut in volume_game.frag).
 */

Texture3D<float4> g_volume : register(t0, space0);
Texture3D<float4> g_glow : register(t1, space0);
SamplerState g_volume_sampler : register(s0, space0);
SamplerState g_glow_sampler : register(s1, space0);
RWTexture3D<float4> g_light : register(u0, space1);

/* The largest light volume: the column walk stops there whatever the uniforms say. */
#define MAX_CELLS 256

cbuffer Light : register(b0, space2)
{
	/* The box of the frame's density, in texture coordinates. */
	float4 density_min;
	float4 density_max;
	/* xyz the light volume's centre in texture coordinates. */
	float4 centre;
	/* Its half size along each of its axes, in texture coordinates. */
	float4 half_size;
	/* The light volume's axes in texture coordinates: axis_z is the light's direction of travel. */
	float4 axis_x;
	float4 axis_y;
	float4 axis_z;
	/* x the extinction of one cell's length along the light per unit of stored density, y the density's level of
	 * detail, z the volume's size in cells, w the scale of the stored glow. */
	float4 params;
};

[numthreads(8, 8, 1)] void main(uint3 id : SV_DispatchThreadID)
{
	uint res = min((uint)params.z, (uint)MAX_CELLS);
	if (id.x >= res || id.y >= res)
		return;
	float3 cell = 2.0 * half_size.xyz / res;
	float3 column = centre.xyz + axis_x.xyz * (-half_size.x + (id.x + 0.5) * cell.x) + axis_y.xyz * (-half_size.y + (id.y + 0.5) * cell.y);
	float tau = 0.0;
	for (uint z = 0; z < res; ++z) {
		float3 p = column + axis_z.xyz * (-half_size.z + (z + 0.5) * cell.z);
		float s = 0.0;
		float3 glow = 0.0;
		if (all(p >= density_min.xyz) && all(p <= density_max.xyz)) {
			s = g_volume.SampleLevel(g_volume_sampler, p, params.y).x * params.x;
			glow = g_glow.SampleLevel(g_glow_sampler, p, 0).rgb * params.w;
		}
		/* the optical depth from the side facing the light to the cell's centre */
		g_light[uint3(id.xy, z)] = float4(glow, tau + 0.5 * s);
		tau += s;
	}
}
