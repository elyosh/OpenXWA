/*
 * volume_game_light.comp for the bricked volume (see below): writes the
 * light volumes of every explosion of the frame in one dispatch, per cell the
 * glow of the fire on the smoke (rgb) and the optical depth toward the light
 * (a). The volumes are blocks of one 3D atlas, g_light, and each explosion's
 * settings are a job in g_jobs. One dispatch for all, rather than one compute
 * pass each, so they run together instead of one after another.
 *
 * The light volume is laid out along the light: its third axis is the
 * light's direction of travel, and each axis covers the box of the frame's
 * density as seen along it. Each thread walks one column from the side facing
 * the light and adds up the optical depth, reading the density from the
 * bricks of the level closest to the cell's size.
 */

/*
 * The bricks (as volume_flyby_gpu.c builds them): each mip level is cut into
 * bricks of BRICK^3 voxels, and the occupied ones are stored in the atlases
 * as SLOT^3 texels with a one-voxel border, so trilinear filtering inside a
 * brick never reads its neighbour in the atlas. g_index (RGBA8, read at texel
 * centres with a point sampler) has one texel per brick, the levels side by side along x: rgb the
 * brick's slot, a 0 for an occupied brick, or for an empty one the Chebyshev
 * distance in bricks to the nearest occupied brick of its level.
 * The atlas read here: g_density_temp (BC5), the density over the frame's
 * largest and the temperature, for every occupied brick.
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

Texture3D<float2> g_density_temp : register(t0, space0);
Texture3D<float4> g_index : register(t1, space0);
/* every stored frame's glow, in tiles of count.y^3 texels, count.z tiles along u and w (bound twice) */
Texture3D<float4> g_glow : register(t2, space0);
Texture3D<float4> g_glow_b : register(t3, space0);
/* the stored frames: their atlas and index (bound twice), for stored frames and cross-fades */
Texture3D<float2> g_stored : register(t4, space0);
Texture3D<float4> g_index_a : register(t5, space0);
Texture3D<float4> g_index_b : register(t6, space0);
SamplerState g_density_temp_sampler : register(s0, space0);
SamplerState g_index_sampler : register(s1, space0);
SamplerState g_glow_sampler : register(s2, space0);
SamplerState g_glow_b_sampler : register(s3, space0);
SamplerState g_stored_sampler : register(s4, space0);
SamplerState g_index_a_sampler : register(s5, space0);
SamplerState g_index_b_sampler : register(s6, space0);
/* every explosion's tables (volume_game_bricks.frag's g_tables), for the albedo under point lights */
Texture2D<float4> g_tables : register(t7, space0);
SamplerState g_tables_sampler : register(s7, space0);

/* One explosion's light volume. */
struct LightJob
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
	/* x the extinction per unit of stored density over the distance between two cells along the light, z the
	 * volume's size in cells, w the scale of the stored glow. */
	float4 params;
	/* The level read: x voxels per axis, y bricks per axis, z its first texel in g_index along x. */
	float4 level;
	/* xyz the volume's first texel in g_light, w its size in cells. */
	float4 atlas_offset;
	/* x the scale of B's glow, 0 for a stored frame (for a frame between two, params.w and this are the scales of
	 * both glows times their share). */
	float4 glow_b;
	/* x 1 / the depth in texels of the atlas this job reads, y 1 / the width in texels of its index, z and w the glow
	 * tiles of frames A and B. */
	float4 scale;
	/* z what the job reads: 0 a built frame (g_density_temp, g_index), 1 a cross-fade, x times A's density plus y
	 * times B's, 2 a stored frame (both from g_stored, g_index_a; B's index w texels after A's along x). */
	float4 fade;
	/* Point lights (a cost test so far): x the first of the job's lights in g_point_lights, y how many, z metres per
	 * texture unit, w the steps toward each light through the smoke (0: unshadowed). */
	float4 point_lights;
	/* x the extinction per metre per unit of stored density, y the lights' strength, z the job's first row in
	 * g_tables, w the cell's half width in metres, squared. */
	float4 point_params;
};

/* A point light as the game's scene stores it (aeron's PbrPointLight), but in the explosion's texture coordinates:
 * position_range xyz the position, w 1 / the range squared (metres); color rgb the intensity, w the radius
 * (metres). */
struct PointLight
{
	float4 position_range;
	float4 color;
	float4 half_axis;
	float4 direction;
};

StructuredBuffer<LightJob> g_jobs : register(t8, space0);
StructuredBuffer<PointLight> g_point_lights : register(t9, space0);
RWTexture3D<float4> g_light : register(u0, space1);

/* The largest light volume: the column walk stops there whatever the jobs say. */
#define MAX_CELLS 128

cbuffer Light : register(b0, space2)
{
	/* xy 1 / the brick atlases' width and height in texels (z: each job's scale.x). */
	float4 atlas;
	/* yz 1 / the indexes' height and depth in texels (x: each job's scale.y). */
	float4 index_scale;
	/* x the number of jobs, y a glow tile's size in texels, z the glow tiles along u and w, w 1 / g_tables' height. */
	float4 count;
};


/* density and temperature */
float2 density_at(float3 p, float4 level, float4 scale)
{
	float3 pv = p * level.x;
	int3 b = brick_of(pv, level.y);
	float3 index_uvw = (float3(b.x + level.z, b.y, b.z) + 0.5) * float3(scale.y, index_scale.yz);
	float4 entry = g_index.SampleLevel(g_index_sampler, index_uvw, 0) * 255.0;
	if (entry.a > 0.5)
		return 0.0;
	return g_density_temp.SampleLevel(g_density_temp_sampler, atlas_texel(pv, b, entry.rgb) * float3(atlas.xy, scale.x), 0);
}

/* a stored frame (fade.y 0), or the cross-fade of stored frames A and B: the density, and A's temperature */
float2 stored_density_at(float3 p, float4 level, float4 scale, float4 fade)
{
	float3 pv = p * level.x;
	int3 b = brick_of(pv, level.y);
	float3 index_uvw = (float3(b.x + level.z, b.y, b.z) + 0.5) * float3(scale.y, index_scale.yz);
	float4 entry_a = g_index_a.SampleLevel(g_index_a_sampler, index_uvw, 0) * 255.0;
	float4 entry_b = fade.y > 0.0 ? g_index_b.SampleLevel(g_index_b_sampler, index_uvw + float3(fade.w * scale.y, 0.0, 0.0), 0) * 255.0
	                              : float4(0.0, 0.0, 0.0, 255.0);
	float3 atlas_scale = float3(atlas.xy, scale.x);
	float2 d = 0.0;
	if (entry_a.a < 0.5) {
		float2 a = g_stored.SampleLevel(g_stored_sampler, atlas_texel(pv, b, entry_a.rgb) * atlas_scale, 0);
		d = float2((fade.y > 0.0 ? fade.x : 1.0) * a.x, a.y);
	}
	if (entry_b.a < 0.5)
		d.x += fade.y * g_stored.SampleLevel(g_stored_sampler, atlas_texel(pv, b, entry_b.rgb) * atlas_scale, 0).x;
	return d;
}

/* the job's density and temperature at p, whatever it reads */
float2 job_density_at(float3 p, LightJob job)
{
	return job.fade.z > 0.5 ? stored_density_at(p, job.level, job.scale, job.fade) : density_at(p, job.level, job.scale);
}

/* The light of the job's point lights at p, as on surfaces (color x window / d^2, d widened by the light's radius and
 * the cell's half width), scattered equally in every direction (the caller applies the albedo). With steps, each
 * light is dimmed by the smoke between p and it, sampled at that many points. */
float3 point_light_at(float3 p, LightJob job)
{
	float3 sum = 0.0;
	uint first = (uint)job.point_lights.x, n = min((uint)job.point_lights.y, 16u), steps = min((uint)job.point_lights.w, 16u);
	for (uint i = 0; i < n; ++i) {
		PointLight light = g_point_lights[first + i];
		float3 dv = (light.position_range.xyz - p) * job.point_lights.z;
		float d2 = dot(dv, dv);
		float q2 = d2 * light.position_range.w;
		if (q2 >= 1.0)
			continue;
		float3 e = light.color.rgb * (1.0 - q2 * q2) / (d2 + light.color.w * light.color.w + job.point_params.w);
		if (steps > 0) {
			float3 to = (light.position_range.xyz - p) / steps;
			float t = 0.0;
			for (uint k = 0; k < steps; ++k)
				t += job_density_at(p + to * (k + 0.5), job).x;
			e *= exp(-t * job.point_params.x * length(to) * job.point_lights.z);
		}
		sum += e;
	}
	return sum;
}

/* Point p of a frame's glow, in tile `tile` of g_glow; kept half a texel inside the tile along u and w, so filtering
 * never reads the next one. */
float3 glow_uvw(float3 p, float tile)
{
	float size = count.y, tiles = count.z;
	float2 t = float2(fmod(tile, tiles), floor(tile / tiles));
	float2 uw = clamp(p.xz, 0.5 / size, 1.0 - 0.5 / size);
	return float3((uw.x + t.x) / tiles, p.y, (uw.y + t.y) / tiles);
}

/* One dispatch for every explosion: thread group z is the job, x and y the columns of its light volume. */
[numthreads(8, 8, 1)] void main(uint3 id : SV_DispatchThreadID)
{
	if (id.z >= (uint)count.x)
		return;
	LightJob job = g_jobs[id.z];
	float4 density_min = job.density_min, density_max = job.density_max, centre = job.centre, half_size = job.half_size;
	float4 axis_x = job.axis_x, axis_y = job.axis_y, axis_z = job.axis_z, params = job.params;
	float4 level = job.level;
	float glow_b = job.glow_b.x;
	uint res = min((uint)job.atlas_offset.w, (uint)MAX_CELLS);
	if (id.x >= res || id.y >= res)
		return;
	uint3 base = (uint3)job.atlas_offset.xyz;
	/* The cells sit on the box's faces and between them (res - 1 intervals), so the march's lookups at the faces
	 * land on the outer cells' centres. */
	float3 cell = 2.0 * half_size.xyz / (res - 1);
	float3 column = centre.xyz + axis_x.xyz * (-half_size.x + id.x * cell.x) + axis_y.xyz * (-half_size.y + id.y * cell.y);
	float tau = 0.0, prev = 0.0;
	for (uint z = 0; z < res; ++z) {
		float3 p = column + axis_z.xyz * (-half_size.z + z * cell.z);
		float s = 0.0;
		float3 glow = 0.0;
		if (all(p >= density_min.xyz) && all(p <= density_max.xyz)) {
			float2 dt = job_density_at(p, job);
			s = dt.x * params.x;
			glow = g_glow.SampleLevel(g_glow_sampler, glow_uvw(p, job.scale.z), 0).rgb * params.w;
			if (glow_b > 0.0)
				glow += g_glow_b.SampleLevel(g_glow_b_sampler, glow_uvw(p, job.scale.w), 0).rgb * glow_b;
			/* the point lights, where the march will see smoke; times the albedo at the cell, from its tables */
			[branch] if (job.point_lights.y > 0.5 && dt.x > 0.002) {
				float albedo = g_tables.SampleLevel(g_tables_sampler,
				                                    float2((dt.y * 15.0 + 0.5) / 16.0, (16.5 + dt.x * 7.0 + job.point_params.z) * count.w), 0).r;
				glow += point_light_at(p, job) * albedo * job.point_params.y;
			}
		}
		/* the optical depth from the face toward the light to this cell, by the trapezoid rule */
		if (z > 0)
			tau += 0.5 * (prev + s);
		prev = s;
		g_light[base + uint3(id.xy, z)] = float4(glow, tau);
	}
}
