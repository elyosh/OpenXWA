/*
 * Draws one frame of the explosion fly-by through the volume, for
 * tools/volume_bench/volume_flyby_gpu.c. This is the march of
 * explosion_bakes/scripts/step0/volume_flyby.py, step for step, so the GPU
 * video can replace the Python one:
 *   - fixed steps along the ray from march.x, every march.y metres;
 *   - the grids (density, temperature, flames, the optical depth toward +X
 *     and the flames blurred over 2, 6 and 16 m) read with trilinear
 *     filtering, and 0 outside the grid;
 *   - the fire from the fitted tables over (temperature, flames) and the
 *     glow weights;
 *   - the smoke's light: the albedo table over (temperature, density) times
 *     a mix of shadow strengths and phases, with an extinction factor and a
 *     tint per colour channel.
 * The tables are in g_tables, one texel per entry, read without filtering:
 *   0..127   the fire per metre (temperature x flames)
 *   128..255 the fire per unit of extinction
 *   256..258 the glow weights
 *   259..386 the albedo (temperature x density), in .r
 * The output is linear colour, before the look.
 */

Texture3D<float> g_density : register(t0, space2);
Texture3D<float> g_temperature : register(t1, space2);
Texture3D<float> g_flames : register(t2, space2);
Texture3D<float> g_tau : register(t3, space2);
Texture3D<float> g_glow0 : register(t4, space2);
Texture3D<float> g_glow1 : register(t5, space2);
Texture3D<float> g_glow2 : register(t6, space2);
Texture2D<float4> g_tables : register(t7, space2);
SamplerState g_s0 : register(s0, space2);
SamplerState g_s1 : register(s1, space2);
SamplerState g_s2 : register(s2, space2);
SamplerState g_s3 : register(s3, space2);
SamplerState g_s4 : register(s4, space2);
SamplerState g_s5 : register(s5, space2);
SamplerState g_s6 : register(s6, space2);
SamplerState g_s7 : register(s7, space2);

/* The most steps per pixel, whatever the uniforms say: a shader that never ends hangs the GPU. */
#define MAX_STEPS 1024
#define NT 16
#define NF 8
#define ND 8
#define NS 6
#define NG 4

cbuffer Flyby : register(b0, space3)
{
	float4 camera_pos;
	/* The camera's axes, right and up scaled by the tangent of the half field of view. */
	float4 camera_right;
	float4 camera_up;
	float4 camera_forward;
	/* x 2 / target width, y 2 / target height. */
	float4 viewport;
	/* xyz the position of voxel 0, w the voxel size in metres. */
	float4 grid;
	/* x the first step's distance, y the step in metres, z the number of steps, w k (extinction per density and metre). */
	float4 march;
	/* x the voxels per axis, y the frame's largest density, z 1 / voxels per axis, w the width of the random offset of
	 * each sample, in voxels (0: none). */
	float4 volume;
	/* The light mix, entry q * NS + j for phase q and shadow strength j. */
	float4 mix[6];
	/* rgb the tint per channel. */
	float4 tints;
	/* rgb the extinction factor per channel. */
	float4 alphas;
	/* The tables' axes (volume_fit's axes.json): x the temperature's offset on its log scale, y 1 / log2(1 + the
	 * temperature axis's top / the offset), z 1 / the flames axis's top. */
	float4 axes;
};

static const float g_shadow[NS] = { 0.0625, 0.125, 0.25, 0.5, 1.0, 2.0 };
static const float g_phase_g[NG] = { -0.3, 0.0, 0.3, 0.6 };

float hg(float g, float c)
{
	return (1.0 - g * g) / (4.0 * 3.14159265358979 * pow(1.0 + g * g - 2.0 * g * c, 1.5));
}

float3 table(int i)
{
	return g_tables.Load(int3(i, 0, 0)).rgb;
}

/* Three numbers in [0, 1) from a pixel and a step: a small integer hash (PCG3D). */
float3 hash3(uint3 v)
{
	v = v * 1664525u + 1013904223u;
	v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
	v ^= v >> 16u;
	v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
	return float3(v) * (1.0 / 4294967296.0);
}

float4 main(float4 position : SV_Position) : SV_Target0
{
	float2 ndc = float2(position.x * viewport.x - 1.0, 1.0 - position.y * viewport.y);
	float3 dir = normalize(camera_forward.xyz + ndc.x * camera_right.xyz + ndc.y * camera_up.xyz);

	/* The phase of this pixel: the angle between the light's travel (-X) and the direction to the camera. */
	float per_shadow[NS];
	[unroll] for (int j = 0; j < NS; ++j) {
		float s = 0.0;
		[unroll] for (int q = 0; q < NG; ++q)
			s += mix[(q * NS + j) / 4][(q * NS + j) % 4] * hg(g_phase_g[q], dir.x);
		per_shadow[j] = s;
	}

	/* The offsets' width per texture axis (z, y, x of the grid): full where the ray runs along the layers, none where it
	 * crosses one every 10 m or less (a voxel is 1 m at 208^3). */
	float3 jitter_width = volume.w * saturate(1.0 - abs(dir.zyx) * 10.0);
	float3 jitter_start = hash3(uint3((uint2)position.xy, 0u));
	float n = volume.x;
	float step_m = march.y;
	float k = march.w;
	float od = 0.0;
	float3 fire = 0.0;
	float3 light = 0.0;
	int steps = min((int)march.z, MAX_STEPS);
	[loop]
	for (int i = 0; i < steps; ++i) {
		float t = march.x + i * step_m;
		float3 idx = (camera_pos.xyz + t * dir - grid.xyz) / grid.w;
		if (any(idx < 0.0) || any(idx > n - 1.0))
			continue;
		/* The grids are numpy arrays (x, y, z), with z the fastest: the texture's u is z. Trilinear filtering has a
		 * kink at every voxel layer, which shows as lines where a ray runs along the layers. Along those axes only,
		 * each step's sample is moved by an offset within volume.w voxels, spread evenly over the steps from a random
		 * start per pixel: along the ray they average the kinks out, as a smoother filter would. */
		float3 jitter = (frac(jitter_start + i * 0.6180339887) - 0.5) * jitter_width;
		float3 uvw = (idx.zyx + 0.5 + jitter) * volume.z;
		float dens = g_density.SampleLevel(g_s0, uvw, 0);
		float sig = dens * k;
		od += sig * step_m;
		if (dens <= 1e-4)
			continue;
		float transmittance = exp(-(od - 0.5 * sig * step_m));
		float w_len = transmittance * step_m;
		float w_den = sig * transmittance * step_m;
		float temp = g_temperature.SampleLevel(g_s1, uvw, 0);
		float flam = g_flames.SampleLevel(g_s2, uvw, 0);
		float tau = g_tau.SampleLevel(g_s3, uvw, 0);

		/* The table coordinates, as volume_fit.py's temp_coord, flame_coord and dens_coord. */
		float u = saturate(log2(1.0 + max(temp, 0.0) / axes.x) * axes.y) * (NT - 1);
		float fv = saturate(flam * axes.z) * (NF - 1);
		float dv = saturate(dens / volume.y) * (ND - 1);
		int iu = min((int)floor(u), NT - 2);
		float fu = u - iu;
		int ifv = min((int)floor(fv), NF - 2);
		float ff = fv - ifv;
		int idv = min((int)floor(dv), ND - 2);
		float fd = dv - idv;

		int c = iu * NF + ifv;
		float w00 = (1 - fu) * (1 - ff), w10 = fu * (1 - ff), w01 = (1 - fu) * ff, w11 = fu * ff;
		float3 e_len = w00 * table(c) + w10 * table(c + NF) + w01 * table(c + 1) + w11 * table(c + NF + 1);
		float3 e_den = w00 * table(128 + c) + w10 * table(128 + c + NF) + w01 * table(128 + c + 1) + w11 * table(128 + c + NF + 1);
		fire += w_len * e_len + w_den * e_den;
		fire += w_den * (g_glow0.SampleLevel(g_s4, uvw, 0) * table(256) + g_glow1.SampleLevel(g_s5, uvw, 0) * table(257) +
						 g_glow2.SampleLevel(g_s6, uvw, 0) * table(258));

		int a = 259 + iu * ND + idv;
		float alb = (1 - fu) * (1 - fd) * table(a).r + fu * (1 - fd) * table(a + ND).r + (1 - fu) * fd * table(a + 1).r +
					fu * fd * table(a + ND + 1).r;
		float base = w_den * alb;
		[unroll] for (int s = 0; s < NS; ++s)
			light += per_shadow[s] * base * exp(-g_shadow[s] * alphas.rgb * tau);
	}
	return float4(fire + light * tints.rgb, 1.0);
}
