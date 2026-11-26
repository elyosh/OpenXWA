/*
 * volume_game_bricks.frag for a frame between two stored frames, A and B,
 * as a cross-fade: every step reads both frames at the same point and blends
 * them, (1 - s) A + s B, with the temperature weighted by the density. Nothing
 * is built beforehand (volume_game_bricks_mid.comp builds the frame moved
 * along the velocity instead), so the cost follows the explosion's size on
 * screen. For explosions small on screen, where the motion between two
 * stored frames is under a voxel of the level they're drawn at.
 *
 * A and B share the stored atlases; each has its own index and flame index,
 * with the same layout. A brick is crossed as empty only if it is empty in
 * both, its distance the smaller of the two.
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
Texture3D<float4> g_index_b : register(t7, space2);
Texture3D<float4> g_flame_index_b : register(t8, space2);
SamplerState g_density_temp_sampler : register(s0, space2);
SamplerState g_flames_sampler : register(s1, space2);
SamplerState g_index_sampler : register(s2, space2);
SamplerState g_flame_index_sampler : register(s3, space2);
SamplerState g_light_sampler : register(s4, space2);
SamplerState g_tables_sampler : register(s5, space2);
SamplerState g_lut_sampler : register(s6, space2);
SamplerState g_index_b_sampler : register(s7, space2);
SamplerState g_flame_index_b_sampler : register(s8, space2);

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
	/* x the optical depth a step may reach at the brick's densest point before steps get longer: a brick whose
	 * densest point stays under it with a step of 2 or 4 is marched with that step. 0: always the base step. */
	float4 thin;
	/* This explosion's rows in g_tables and g_light_lut, which hold every explosion's (24 and 32 rows each): x 1 /
	 * g_tables' height, y its first row; z 1 / g_light_lut's height, w its first row. */
	float4 tables;
	/* x (1 - s) times A's largest density over the blend's, y s times B's over the blend's (the blend's is march.y's
	 * scale), z s, w how far B's index is from A's along x, in texels (both frames' indexes are regions of the same
	 * textures, bound twice). */
	float4 fade;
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

	float jitter = frac(52.9829189 * frac(dot(position.xy, float2(0.06711056, 0.00583715))));
	float t = t_near + jitter * dt;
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
		float3 index_uvw_b = index_uvw + float3(fade.w * index_scale.x, 0.0, 0.0);
		float4 entry_b = g_index_b.SampleLevel(g_index_b_sampler, index_uvw_b, 0) * 255.0;
		bool has_a = entry.a < 0.5, has_b = entry_b.a < 0.5;
		/* where the ray leaves the brick */
		float3 face = (b + step(0.0, rd)) * BRICK / n;
		float3 tt = (face - ro) * inv_rd;
		float t_exit = max(min(tt.x, min(tt.y, tt.z)), t);
		if (!has_a && !has_b) {
			/* Empty in both: cross the bricks both distances guarantee empty, always moving forward. */
			t = t_exit + max(min(entry.a, entry_b.a) - 1.0, 0.0) * brick_m + 0.01 * brick_m;
			continue;
		}
		float t_end = min(t_exit, t_far);
		if (t_end <= t) {
			/* rounding: no step fits in this brick, move on */
			t += 0.01 * brick_m;
			continue;
		}
		/* each frame's flames, if it has any here, and the blend's densest point */
		float4 flame_a = g_flame_index.SampleLevel(g_flame_index_sampler, index_uvw, 0) * 255.0;
		float4 flame_b = g_flame_index_b.SampleLevel(g_flame_index_b_sampler, index_uvw_b, 0) * 255.0;
		bool flames_a = has_a && flame_a.r < 254.5, flames_b = has_b && flame_b.r < 254.5;
		float densest = (has_a ? fade.x * flame_a.a : 0.0) + (has_b ? fade.y * flame_b.a : 0.0);
		float tau_base = densest / 255.0 * k * dt;
		float mult = tau_base * 4.0 <= thin.x ? 4.0 : tau_base * 2.0 <= thin.x ? 2.0 : 1.0;
		float dt_b = dt * mult;
		[loop]
		while (t < t_end && steps_left > 0) {
			--steps_left;
			float3 p = (ro + t * rd) * n;
			float2 va = has_a ? g_density_temp.SampleLevel(g_density_temp_sampler, atlas_texel(p, b, entry.rgb) * atlas.xyz, 0) : 0.0;
			float2 vb = has_b ? g_density_temp.SampleLevel(g_density_temp_sampler, atlas_texel(p, b, entry_b.rgb) * atlas.xyz, 0) : 0.0;
			float da = fade.x * va.x, db = fade.y * vb.x;
			float dens = da + db;
			if (dens > 0.002) {
				float fa = flames_a ? g_flames.SampleLevel(g_flames_sampler, atlas_texel(p, b, flame_a.rgb) * atlas.xyz, 0) : 0.0;
				float fb = flames_b ? g_flames.SampleLevel(g_flames_sampler, atlas_texel(p, b, flame_b.rgb) * atlas.xyz, 0) : 0.0;
				/* the temperature weighted by the density, so an empty side doesn't cool the edges */
				float2 tf = float2((da * va.y + db * vb.y) / dens, (1.0 - fade.z) * fa + fade.z * fb);
				float sig = dens * k;
				float a = 1.0 - exp(-sig * dt_b);
				float3 uvw = ro + t * rd;
				float3 la = float3(dot(uvw, light_x.xyz), dot(uvw, light_y.xyz), dot(uvw, light_z.xyz)) + light_origin.xyz;
				float4 light = g_light.SampleLevel(g_light_sampler, la, 0);
				float tu = (tf.x * 15.0 + 0.5) / 16.0;
				/* the rows: 0-7 the fire per metre, 8-15 per unit of extinction, 16-23 the albedo */
				float fr = tf.y * 7.0 + 0.5 + tables.y;
				float3 e_len = g_tables.SampleLevel(g_tables_sampler, float2(tu, fr * tables.x), 0).rgb;
				float3 e_den = g_tables.SampleLevel(g_tables_sampler, float2(tu, (fr + 8.0) * tables.x), 0).rgb;
				float albedo = g_tables.SampleLevel(g_tables_sampler, float2(tu, (16.5 + dens * 7.0 + tables.y) * tables.x), 0).r;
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
