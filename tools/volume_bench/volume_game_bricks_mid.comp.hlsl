/*
 * Builds an explosion frame between two stored frames, A and B, for the
 * bricked volume (volume_game_bricks.frag), so only every 2nd simulation
 * frame needs storing. At time s between them (0 at A, 1 at B), the value at
 * point p is
 *     (1 - s) A(p - s v) + s B(p + (1 - s) v),
 * with v the displacement from A to B at p (g_velocity): both frames moved
 * along the motion to where they would be at time s, then blended.
 *
 * The output is bricked like the stored frames, in uncompressed atlases
 * (RG8 density and temperature, R8 flames), so the march and the light pass
 * read it as they read a stored frame. The CPU picks the bricks that can hold
 * anything at time s and gives each a slot (g_bricks). One thread writes one
 * texel of a brick's slot, border included.
 */

/*
 * The bricks (as volume_flyby_gpu.c builds them): each mip level is cut into
 * bricks of BRICK^3 voxels, and the occupied ones are stored in the atlases
 * as SLOT^3 texels with a one-voxel border, so trilinear filtering inside a
 * brick never reads its neighbour in the atlas. The indexes (RGBA8, read at
 * texel centres with a point sampler) have one texel per brick, the levels
 * side by side along x: rgb the brick's slot, a 0 for an occupied brick (more
 * for an empty one). The flame indexes: rgb the brick's flame slot, r 255 for
 * a brick without flames.
 * A and B share the stored atlases: g_density_temp (BC5), the density over
 * the frame's largest and the temperature on the tables' log scale;
 * g_flames (BC4), the flames over the flames axis's top.
 */
#define BRICK 10.0
#define SLOT 12.0

int3 brick_of(float3 pv, float bricks_per_axis)
{
	return (int3)clamp(floor(pv / BRICK), 0.0, bricks_per_axis - 1.0);
}

float3 atlas_texel(float3 pv, int3 b, float3 slot)
{
	return slot * SLOT + 1.0 + (pv - b * BRICK);
}

Texture3D<float2> g_density_temp : register(t0, space0);
Texture3D<float> g_flames : register(t1, space0);
Texture3D<float4> g_index_a : register(t2, space0);
Texture3D<float4> g_index_b : register(t3, space0);
Texture3D<float4> g_flame_index_a : register(t4, space0);
Texture3D<float4> g_flame_index_b : register(t5, space0);
Texture3D<float4> g_velocity : register(t6, space0);
SamplerState g_density_temp_sampler : register(s0, space0);
SamplerState g_flames_sampler : register(s1, space0);
SamplerState g_index_a_sampler : register(s2, space0);
SamplerState g_index_b_sampler : register(s3, space0);
SamplerState g_flame_index_a_sampler : register(s4, space0);
SamplerState g_flame_index_b_sampler : register(s5, space0);
SamplerState g_velocity_sampler : register(s6, space0);

/* One brick to build: brick.xyz its position in its level, brick.w the level, plus 256 times frame A's region of the
 * indexes and 65536 times frame B's (region r at r * count.y along x); slot.xyz its slot in the output
 * atlases, slot.w its flame slot (u | v << 8 | w << 16), 0xffffffff for none. */
struct MidBrick
{
	uint4 brick;
	uint4 slot;
};

StructuredBuffer<MidBrick> g_bricks : register(t7, space0);
RWTexture3D<float2> g_mid_density_temp : register(u0, space1);
RWTexture3D<float> g_mid_flames : register(u1, space1);

#define MAX_LEVELS 8

cbuffer Mid : register(b0, space2)
{
	/* x (1 - s) times A's largest density over the output's, y s times B's over the output's, z s, w the largest
	 * velocity component (g_velocity holds v / w * 0.5 + 0.5, in texture coordinates). */
	float4 weights;
	/* xyz 1 / the stored atlases' size in texels. */
	float4 atlas;
	/* xyz 1 / the indexes' size in texels. */
	float4 index_scale;
	/* x the number of bricks, y the width of one copy of the indexes in texels. */
	float4 count;
	/* per level: x voxels per axis, y bricks per axis, z its first texel in the indexes along x */
	float4 levels[MAX_LEVELS];
};

/* density, temperature and flames of one stored frame at texture coordinates p, 0 in its empty bricks */
float3 frame_at(float3 p, float4 level, Texture3D<float4> index, SamplerState index_sampler, Texture3D<float4> flame_index,
                SamplerState flame_index_sampler)
{
	float3 pv = p * level.x;
	int3 b = brick_of(pv, level.y);
	float3 index_uvw = (float3(b.x + level.z, b.y, b.z) + 0.5) * index_scale.xyz;
	float4 entry = index.SampleLevel(index_sampler, index_uvw, 0) * 255.0;
	if (entry.a > 0.5)
		return 0.0;
	float2 dt = g_density_temp.SampleLevel(g_density_temp_sampler, atlas_texel(pv, b, entry.rgb) * atlas.xyz, 0);
	float4 flame_entry = flame_index.SampleLevel(flame_index_sampler, index_uvw, 0) * 255.0;
	float flames = 0.0;
	if (flame_entry.r < 254.5)
		flames = g_flames.SampleLevel(g_flames_sampler, atlas_texel(pv, b, flame_entry.rgb) * atlas.xyz, 0);
	return float3(dt, flames);
}

/* Thread x, y: the texel in the slot along u and v; z: 12 per brick, the texel along w. */
[numthreads(4, 4, 4)] void main(uint3 id : SV_DispatchThreadID)
{
	uint index = id.z / 12;
	if (index >= (uint)count.x || id.x >= 12 || id.y >= 12)
		return;
	uint3 local = uint3(id.x, id.y, id.z % 12);
	MidBrick mb = g_bricks[index];
	float4 level = levels[min(mb.brick.w & 255, (uint)(MAX_LEVELS - 1))];
	float4 level_a = level, level_b = level;
	level_a.z += ((mb.brick.w >> 8) & 255) * count.y;
	level_b.z += (mb.brick.w >> 16) * count.y;
	/* the texel's voxel in the level, its border clamped to the level as the stored bricks are */
	float3 voxel = clamp(float3(mb.brick.xyz) * BRICK - 1.0 + float3(local), 0.0, level.x - 1.0);
	float3 p = (voxel + 0.5) / level.x;
	float s = weights.z;
	float3 v = (g_velocity.SampleLevel(g_velocity_sampler, p, 0).xyz * 2.0 - 1.0) * weights.w;
	float3 a = frame_at(p - s * v, level_a, g_index_a, g_index_a_sampler, g_flame_index_a, g_flame_index_a_sampler);
	float3 b = frame_at(p + (1.0 - s) * v, level_b, g_index_b, g_index_b_sampler, g_flame_index_b, g_flame_index_b_sampler);
	float da = weights.x * a.x, db = weights.y * b.x;
	float density = da + db;
	/* the temperature weighted by the density, so an empty side doesn't cool the edges */
	float temperature = density > 1e-5 ? (da * a.y + db * b.y) / density : (1.0 - s) * a.y + s * b.y;
	uint3 texel = mb.slot.xyz * 12 + local;
	g_mid_density_temp[texel] = float2(density, temperature);
	if (mb.slot.w != 0xffffffffu) {
		uint3 flame_slot = uint3(mb.slot.w & 255, (mb.slot.w >> 8) & 255, (mb.slot.w >> 16) & 255);
		g_mid_flames[flame_slot * 12 + local] = (1.0 - s) * a.z + s * b.z;
	}
}
