/*
 * Ray-marches one explosion volume, for tools/volume_bench.
 *
 * The volume is EmberGen's domain, a cube centred on box.xyz with half size
 * box.w. The ray is clipped to the box of this frame's density, and then
 * walks a grid of 4 m bricks:
 *   - an empty brick: one read of the brick distance field, then a jump past
 *     every brick that the distance guarantees empty;
 *   - an occupied brick: steps through it without checking again. A step
 *     reads the voxel (RG8: density and temperature) at the level of detail
 *     for the explosion's size on screen, and where there is density, the
 *     light volume (sun shadow and albedo, written each frame by
 *     volume_bench_light.comp) and, where it is hot, the fire colour.
 * The march stops once the ray is nearly opaque.
 *
 * The output has premultiplied alpha.
 */

Texture3D<float2> g_density : register(t0, space2);
Texture3D<float> g_distance : register(t1, space2);
Texture3D<float4> g_light : register(t2, space2);
Texture2D<float4> g_fire : register(t3, space2);
SamplerState g_density_sampler : register(s0, space2);
SamplerState g_point : register(s1, space2);
SamplerState g_light_sampler : register(s2, space2);
SamplerState g_fire_sampler : register(s3, space2);

/* The most loop iterations (empty-brick jumps and occupied bricks) and density steps per pixel. */
#define MAX_ITERATIONS 1024
#define MAX_STEPS 4096

cbuffer March : register(b0, space3)
{
	float4 camera_pos;
	/* The camera's axes, right and up scaled by the tangent of the half field of view. */
	float4 camera_right;
	float4 camera_up;
	float4 camera_forward;
	/* x 2 / target width, y 2 / target height. */
	float4 viewport;
	/* xyz the domain's centre, w its half size. */
	float4 box;
	/* The box of this frame's density, in texture coordinates. */
	float4 density_min;
	float4 density_max;
	/* x the step in metres, y the extinction per unit of stored density and metre,
	 * z the density's level of detail, w the steps in one brick. */
	float4 march;
	/* x bricks per axis, y a brick's size in metres, z the fire's brightness. */
	float4 bricks;
};

float4 main(float4 position : SV_Position) : SV_Target0
{
	float2 ndc = float2(position.x * viewport.x - 1.0, 1.0 - position.y * viewport.y);
	float3 dir = normalize(camera_forward.xyz + ndc.x * camera_right.xyz + ndc.y * camera_up.xyz);
	/* The ray in texture coordinates, with t in metres. */
	float inv_size = 0.5 / box.w;
	float3 ro = (camera_pos.xyz - box.xyz) * inv_size + 0.5;
	float3 rd = dir * inv_size;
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
	float3 light_scale = 1.0 / (density_max.xyz - density_min.xyz);

	/* A per-pixel offset of the first step, so the steps don't show as bands. */
	float jitter = frac(52.9829189 * frac(dot(position.xy, float2(0.06711056, 0.00583715))));
	float t = t_near + jitter * dt;
	float transmittance = 1.0;
	float3 color = 0.0;
	float step_extinction = k * dt;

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
			float2 v = g_density.SampleLevel(g_density_sampler, p, lod);
			if (v.x > 0.002) {
				float a = 1.0 - exp2(-v.x * step_extinction * 1.4426950);
				float3 lit = g_light.SampleLevel(g_light_sampler, (p - density_min.xyz) * light_scale, 0).rgb;
				/* Fire only where it is hotter than about 1000 (temperature / 3000 above 0.33). */
				if (v.y > 0.33)
					lit += g_fire.SampleLevel(g_fire_sampler, float2(v.y, 0.5), 0).rgb * bricks.z;
				color += transmittance * a * lit;
				transmittance *= 1.0 - a;
			}
			t += dt;
		}
		if (transmittance < 0.02)
			break;
	}
	return float4(color, 1.0 - transmittance);
}
