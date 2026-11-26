/*
 * The game version of the explosion volume on its storage layout: bricks in
 * BC4 / BC5 atlases (see below), for tools/volume_bench. The look
 * is volume_game.frag's; the light volumes are blocks of one atlas, written
 * by volume_game_bricks_light.comp.
 *
 * The march walks the bricks of one mip level, picked from the explosion's
 * size on screen: an empty brick is crossed in one jump, past every brick its
 * distance guarantees empty; an occupied brick is stepped through, every
 * step reading the density and temperature, and in a brick with flames,
 * where there is smoke, the flames. Thin bricks can take longer steps (see
 * thin). The steps keep an even spacing across bricks. The march stops once
 * nearly opaque. The output has premultiplied alpha.
 */

/*
 * The bricks (as volume_flyby_gpu.c builds them): each mip level is cut into
 * bricks of BRICK^3 voxels, and the occupied ones are stored in the atlases
 * as SLOT^3 texels with a one-voxel border, so trilinear filtering inside a
 * brick never reads its neighbour in the atlas. g_index (RGBA8, read at texel
 * centres with a point sampler) has one texel per brick, the levels side by side along x: rgb the
 * brick's slot, a 0 for an occupied brick, or for an empty one the Chebyshev
 * distance in bricks to the nearest occupied brick of its level.
 * The atlases: g_density_temp (BC5), the density over the frame's largest
 * and the temperature on the tables' log scale, for every occupied brick;
 * g_flames (BC4), the flames over the flames axis's top, only for the bricks with flames, at
 * their own slots. g_flame_index, per brick: rgb the flame slot (r 255 for a
 * brick without flames), a the brick's largest density over the frame's
 * largest.
 */
#define BRICK 10.0
#define SLOT 12.0

/* The brick of level-voxel position pv (voxel centres at i + 0.5), clamped to the level. */
int3 brick_of(float3 pv, float bricks_per_axis)
{
	return (int3)clamp(floor(pv / BRICK), 0.0, bricks_per_axis - 1.0);
}

/* The atlas texel position, in texels, of level-voxel position pv inside occupied brick b at slot `slot`. */
float3 atlas_texel(float3 pv, int3 b, float3 slot)
{
	return slot * SLOT + 1.0 + (pv - b * BRICK);
}

Texture3D<float2> g_density_temp : register(t0, space2);
Texture3D<float> g_flames : register(t1, space2);
Texture3D<float4> g_index : register(t2, space2);
Texture3D<float4> g_flame_index : register(t3, space2);
Texture3D<float4> g_light : register(t4, space2);
Texture2D<float4> g_tables : register(t5, space2);
Texture2D<float4> g_light_lut : register(t6, space2);
/* The density alone in BC4, at the same places as g_density_temp (temp_level.w 2) */
Texture3D<float> g_density4 : register(t7, space2);
SamplerState g_density_temp_sampler : register(s0, space2);
SamplerState g_flames_sampler : register(s1, space2);
SamplerState g_index_sampler : register(s2, space2);
SamplerState g_flame_index_sampler : register(s3, space2);
SamplerState g_light_sampler : register(s4, space2);
SamplerState g_tables_sampler : register(s5, space2);
SamplerState g_lut_sampler : register(s6, space2);
SamplerState g_density4_sampler : register(s7, space2);

/* The most bricks (jumps and occupied bricks) and density steps per pixel. */
#define MAX_ITERATIONS 1024
#define MAX_STEPS 4096

cbuffer March : register(b0, space3)
{
	/* The camera in texture coordinates (the domain is 0..1). */
	float4 camera_tex;
	/* The camera's axes in world space, right and up scaled by the tangent of the half field of view. */
	float4 camera_right;
	float4 camera_up;
	float4 camera_forward;
	/* x 2 / target width, y 2 / target height. */
	float4 viewport;
	/* The box of this frame's density, in texture coordinates. */
	float4 density_min;
	float4 density_max;
	/* x the step in metres, y the extinction per unit of stored density and metre, z texture units per metre,
	 * w the largest optical depth in g_light_lut. */
	float4 march;
	/* The level: x voxels per axis, y bricks per axis, z its first texel in g_index along x, w a brick's size in
	 * metres. */
	float4 level;
	/* xyz 1 / the atlases' size in texels. */
	float4 atlas;
	/* The direction toward the light, in world space. */
	float4 to_light;
	/* The position in the light atlas of texture coordinates p: (dot(p, light_x), dot(p, light_y),
	 * dot(p, light_z)) + light_origin. It puts the faces of the density's box on the centres of the outer cells of
	 * this explosion's block, so filtering never reads the next block. */
	float4 light_origin;
	float4 light_x;
	float4 light_y;
	float4 light_z;
	/* 1 / g_index's size in texels. */
	float4 index_scale;
	/* w: the stored density times w is the albedo table's density coordinate (the fit's densest value can differ from
	 * the one the density is stored over); 0 means 1. z: the width of the sample offsets, in voxels (0: none, at most 1), see main. y: a cost test, one more light read per step. x the optical depth a step may reach at the brick's densest point before steps get longer: a brick whose
	 * densest point stays under it with a step of 2 or 4 is marched with that step. 0: always the base step. */
	float4 thin;
	/* This explosion's rows in g_tables and g_light_lut, which hold every explosion's (24 and 32 rows each): x 1 /
	 * g_tables' height, y its first row; z 1 / g_light_lut's height, w its first row. */
	float4 tables;
	/* A test of storing the temperature only at the next coarser level: when w is 1, the temperature is read from that
	 * level's bricks. x its voxels per axis, y its bricks per axis, z its first texel in g_index along x minus this
	 * level's. A brick of this level lies inside one brick of the next, so one index read per brick finds it. When w is
	 * 2, the density is also read from g_density4 (BC4) instead of g_density_temp (BC5), as if this level stored only
	 * the density. */
	float4 temp_level;
};

float4 main(float4 position : SV_Position) : SV_Target0
{
	float2 ndc = float2(position.x * viewport.x - 1.0, 1.0 - position.y * viewport.y);
	float3 dir = normalize(camera_forward.xyz + ndc.x * camera_right.xyz + ndc.y * camera_up.xyz);
	/* The ray in texture coordinates, with t in metres; the texture's axes are the world's z, y, x. */
	float3 ro = camera_tex.xyz;
	float3 rd = dir.zyx * march.z;
	float3 inv_rd = 1.0 / rd;

	float3 ta = (density_min.xyz - ro) * inv_rd;
	float3 tb = (density_max.xyz - ro) * inv_rd;
	float3 tmin = min(ta, tb);
	float3 tmax = max(ta, tb);
	float t_near = max(max(tmin.x, tmin.y), max(tmin.z, 0.0));
	float t_far = min(min(tmax.x, tmax.y), tmax.z);
	if (t_far <= t_near)
		discard;

	float dt = march.x;
	float k = march.y;
	float n = level.x;
	float nb = level.y;
	float brick_m = level.w;
	float lut_v = ((dot(dir, to_light.xyz) * 0.5 + 0.5) * 31.0 + 0.5 + tables.w) * tables.z;
	float inv_tau_max = 1.0 / march.w;
	float albedo_scale = thin.w > 0.0 ? thin.w : 1.0;

	float jitter = frac(52.9829189 * frac(dot(position.xy, float2(0.06711056, 0.00583715))));
	float t = t_near + jitter * dt;
	/* Trilinear filtering has a kink at every voxel layer, which shows as lines where a ray runs along the layers. Along
	 * those axes only (crossing a layer every 10 m or less at 1 m voxels, scaled with the level), each step's sample
	 * moves by an offset within thin.z voxels, spread evenly over the steps from a start per pixel: along the ray they
	 * average the kinks out, as a smoother filter would. At most half a voxel each way, so the brick's one-voxel
	 * border is never passed. */
	/* thin.z 2: a cost test, offsets of a full voxel along every axis, for every ray */
	float3 offset_width = thin.z > 1.5 ? 1.0 : min(thin.z, 1.0) * saturate(1.0 - abs(rd * n) * 10.0);
	float3 offset_start = frac(jitter * float3(7.0, 13.0, 29.0) + float3(0.0, 0.333, 0.667));
	float transmittance = 1.0;
	float3 color = 0.0;

	/* Hard limits on the loops, whatever the numbers: a shader that never ends hangs the GPU. */
	int iterations = 0;
	int steps_left = MAX_STEPS;
	[loop]
	while (t < t_far && iterations < MAX_ITERATIONS && steps_left > 0) {
		++iterations;
		/* The brick just ahead of t, so a point on a face belongs to the brick the ray enters. */
		float3 pv = (ro + (t + 0.001) * rd) * n;
		int3 b = brick_of(pv, nb);
		float3 index_uvw = (float3(b.x + level.z, b.y, b.z) + 0.5) * index_scale.xyz;
		float4 entry = g_index.SampleLevel(g_index_sampler, index_uvw, 0) * 255.0;
		/* where the ray leaves the brick */
		float3 face = (b + step(0.0, rd)) * BRICK / n;
		float3 tt = (face - ro) * inv_rd;
		float t_exit = max(min(tt.x, min(tt.y, tt.z)), t);
		if (entry.a > 0.5) {
			/* Empty: cross the bricks its distance guarantees empty, always moving forward. */
			t = t_exit + max(entry.a - 1.0, 0.0) * brick_m + 0.01 * brick_m;
			continue;
		}
		float t_end = min(t_exit, t_far);
		if (t_end <= t) {
			/* rounding: no step fits in this brick, move on */
			t += 0.01 * brick_m;
			continue;
		}
		/* the brick's flames, if it has any, and its densest point */
		float4 flame_entry = g_flame_index.SampleLevel(g_flame_index_sampler, index_uvw, 0) * 255.0;
		bool has_flames = flame_entry.r < 254.5;
		/* Thin bricks get longer steps: 2 or 4 times the base step, when even the densest point stays under the
		 * optical depth thin.x per step. Each step's light is integrated over its length, so only detail is lost. */
		float tau_base = flame_entry.a / 255.0 * k * dt;
		float mult = tau_base * 4.0 <= thin.x ? 4.0 : tau_base * 2.0 <= thin.x ? 2.0 : 1.0;
		float dt_b = dt * mult;
		/* temp_level: the coarser level's brick around this one (its index entry; occupied whenever this one is, unless
		 * its density rounds to zero, in which case this level's temperature is kept) */
		bool coarse_temp = false;
		int3 b1 = 0;
		float4 entry1 = 0.0;
		float to_coarse = temp_level.x / n;
		bool density_alone = temp_level.w > 1.5 && temp_level.x > 0.5;
		if (temp_level.w > 0.5 && temp_level.x > 0.5) {
			b1 = brick_of(pv * to_coarse, temp_level.y);
			entry1 = g_index.SampleLevel(g_index_sampler, (float3(b1.x + level.z + temp_level.z, b1.y, b1.z) + 0.5) * index_scale.xyz, 0) * 255.0;
			coarse_temp = entry1.a < 0.5;
		}
		[loop]
		while (t < t_end && steps_left > 0) {
			--steps_left;
			float3 p = (ro + t * rd) * n + (frac(offset_start + (float)steps_left * 0.6180339887) - 0.5) * offset_width;
			float2 dt2 = 0.0;
			float dens;
			[branch] if (density_alone) {
				dens = g_density4.SampleLevel(g_density4_sampler, atlas_texel(p, b, entry.rgb) * atlas.xyz, 0);
			} else {
				dt2 = g_density_temp.SampleLevel(g_density_temp_sampler, atlas_texel(p, b, entry.rgb) * atlas.xyz, 0);
				dens = dt2.x;
			}
			if (dens > 0.002) {
				float flames = has_flames ? g_flames.SampleLevel(g_flames_sampler, atlas_texel(p, b, flame_entry.rgb) * atlas.xyz, 0) : 0.0;
				float temperature = dt2.y;
				if (coarse_temp)
					temperature = g_density_temp.SampleLevel(g_density_temp_sampler, atlas_texel(p * to_coarse, b1, entry1.rgb) * atlas.xyz, 0).y;
				float2 tf = float2(temperature, flames);
				float sig = dens * k;
				float a = 1.0 - exp(-sig * dt_b);
				float3 uvw = ro + t * rd;
				float3 la = float3(dot(uvw, light_x.xyz), dot(uvw, light_y.xyz), dot(uvw, light_z.xyz)) + light_origin.xyz;
				float4 light = g_light.SampleLevel(g_light_sampler, la, 0);
				/* thin.y: a cost test, one more read per step, as a second light grid would need */
				[branch] if (thin.y > 0.5)
					light.rgb += g_light.SampleLevel(g_light_sampler, la * 0.999 + 0.0005, 0).rgb * 1e-6;
				float tu = (tf.x * 15.0 + 0.5) / 16.0;
				/* the rows: 0-7 the fire per metre, 8-15 per unit of extinction, 16-23 the albedo */
				float fr = tf.y * 7.0 + 0.5 + tables.y;
				float3 e_len = g_tables.SampleLevel(g_tables_sampler, float2(tu, fr * tables.x), 0).rgb;
				float3 e_den = g_tables.SampleLevel(g_tables_sampler, float2(tu, (fr + 8.0) * tables.x), 0).rgb;
				float albedo = g_tables.SampleLevel(g_tables_sampler, float2(tu, (16.5 + saturate(dens * albedo_scale) * 7.0 + tables.y) * tables.x), 0).r;
				float lut_u = (sqrt(saturate(light.a * inv_tau_max)) * 63.0 + 0.5) / 64.0;
				float3 lit = g_light_lut.SampleLevel(g_lut_sampler, float2(lut_u, lut_v), 0).rgb;
				color += transmittance * (e_len * (a / max(sig, 1e-6)) + a * (e_den + light.rgb + albedo * lit));
				transmittance *= 1.0 - a;
			}
			t += dt_b;
		}
		if (transmittance < 0.02)
			break;
	}
	return float4(color, 1.0 - transmittance);
}
