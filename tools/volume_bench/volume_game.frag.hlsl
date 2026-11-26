/*
 * The game version of the explosion volume, with the fitted look of the
 * volume study (docs/explosion_volume.md), for tools/volume_bench.
 *
 * Baked per frame:
 *   - g_volume, RGBA8 with mips: the density over the frame's largest, the
 *     temperature on the tables' log scale, the flames over 2.8;
 *   - g_distance: per 4 m brick, the Chebyshev distance in bricks to the
 *     nearest occupied brick;
 *   - g_tables, 16 x 24: rows 0-7 the fire per metre and rows 8-15 the fire
 *     per unit of extinction, over (temperature, flames); rows 16-23 the
 *     albedo (.r) over (temperature, density);
 *   - g_light_lut, 64 x 32: the fitted smoke lighting (shadow strengths,
 *     phases, extinction factors and tints) per unit of albedo, over the
 *     optical depth toward the light (square root scale) and the cosine of
 *     the angle between the ray and the light.
 * Written each frame by volume_game_light.comp: g_light, the glow (rgb) and
 * the optical depth toward the light (a), in a cube laid out along the light.
 *
 * The march is volume_bench_march.frag's: clipped to the density's box,
 * empty bricks crossed in one jump, occupied bricks stepped at the level of
 * detail for the explosion's size on screen, and an early stop once nearly
 * opaque. Each step's light is integrated over its length, so larger steps
 * stay correct. The output has premultiplied alpha.
 */

Texture3D<float4> g_volume : register(t0, space2);
Texture3D<float> g_distance : register(t1, space2);
Texture3D<float4> g_light : register(t2, space2);
Texture2D<float4> g_tables : register(t3, space2);
Texture2D<float4> g_light_lut : register(t4, space2);
SamplerState g_volume_sampler : register(s0, space2);
SamplerState g_point : register(s1, space2);
SamplerState g_light_sampler : register(s2, space2);
SamplerState g_tables_sampler : register(s3, space2);
SamplerState g_lut_sampler : register(s4, space2);

/* The most loop iterations (empty-brick jumps and occupied bricks) and density steps per pixel. */
#define MAX_ITERATIONS 1024
#define MAX_STEPS 4096

cbuffer March : register(b0, space3)
{
	/* The camera in texture coordinates. */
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
	/* x the step in metres, y the extinction per unit of stored density and metre, z the density's level of
	 * detail, w the steps in one brick. */
	float4 march;
	/* x bricks per axis, y a brick's size in metres, z texture units per metre, w the largest optical depth in
	 * g_light_lut. */
	float4 bricks;
	/* The direction toward the light, in world space. */
	float4 to_light;
	/* The light volume: its centre in texture coordinates, its axes in texture coordinates divided by its size
	 * along them. */
	float4 light_centre;
	float4 light_x;
	float4 light_y;
	float4 light_z;
};

float4 main(float4 position : SV_Position) : SV_Target0
{
	float2 ndc = float2(position.x * viewport.x - 1.0, 1.0 - position.y * viewport.y);
	float3 dir = normalize(camera_forward.xyz + ndc.x * camera_right.xyz + ndc.y * camera_up.xyz);
	/* The ray in texture coordinates, with t in metres. The grids are numpy arrays (x, y, z) with z the fastest,
	 * so the texture's axes are the world's z, y, x. */
	float3 ro = camera_tex.xyz;
	float3 rd = dir.zyx * bricks.z;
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
	float lod = march.z;
	int brick_steps = (int)march.w;
	float nb = bricks.x;
	float brick_m = bricks.y;
	/* The lighting table's row: the angle to the light doesn't change along the ray. */
	float lut_v = ((dot(dir, to_light.xyz) * 0.5 + 0.5) * 31.0 + 0.5) / 32.0;
	float inv_tau_max = 1.0 / bricks.w;

	/* A per-pixel offset of the first step, so the steps don't show as bands. */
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
		float3 uvw = ro + t * rd;
		float d = g_distance.SampleLevel(g_point, uvw, 0) * 255.0;
		if (d > 0.5) {
			/* Leave this brick, then cross the bricks the distance guarantees empty. Rounding near a brick's
			 * face can make the exit distance negative, so it is clamped, and every jump moves forward by at
			 * least a hundredth of a brick. */
			float3 cell = floor(uvw * nb);
			float3 next = (cell + step(0.0, rd)) / nb;
			float3 tt = (next - uvw) * inv_rd;
			float exit = max(min(tt.x, min(tt.y, tt.z)), 0.0);
			t += exit + max(d - 2.0, 0.0) * brick_m + 0.01 * brick_m;
			continue;
		}
		int n = min(brick_steps, steps_left);
		steps_left -= n;
		[loop]
		for (int i = 0; i < n && t < t_far; ++i) {
			float3 p = ro + t * rd;
			float4 v = g_volume.SampleLevel(g_volume_sampler, p, lod);
			if (v.x > 0.002) {
				float sig = v.x * k;
				float a = 1.0 - exp(-sig * dt);
				float3 q = p - light_centre.xyz;
				float3 lc = float3(dot(q, light_x.xyz), dot(q, light_y.xyz), dot(q, light_z.xyz)) + 0.5;
				float4 light = g_light.SampleLevel(g_light_sampler, lc, 0);
				/* the tables: texel centres at the table coordinates, as volume_fit.py's bilinear lookups */
				float tu = (v.y * 15.0 + 0.5) / 16.0;
				float fv = (v.z * 7.0 + 0.5) / 24.0;
				float3 e_len = g_tables.SampleLevel(g_tables_sampler, float2(tu, fv), 0).rgb;
				float3 e_den = g_tables.SampleLevel(g_tables_sampler, float2(tu, fv + 8.0 / 24.0), 0).rgb;
				float albedo = g_tables.SampleLevel(g_tables_sampler, float2(tu, (16.5 + v.x * 7.0) / 24.0), 0).r;
				float lut_u = (sqrt(saturate(light.a * inv_tau_max)) * 63.0 + 0.5) / 64.0;
				float3 lit = g_light_lut.SampleLevel(g_lut_sampler, float2(lut_u, lut_v), 0).rgb;
				/* the fire per metre over the step is a / sig of its length; the rest scales with the extinction */
				color += transmittance * (e_len * (a / max(sig, 1e-6)) + a * (e_den + light.rgb + albedo * lit));
				transmittance *= 1.0 - a;
			}
			t += dt;
		}
		if (transmittance < 0.02)
			break;
	}
	return float4(color, 1.0 - transmittance);
}
