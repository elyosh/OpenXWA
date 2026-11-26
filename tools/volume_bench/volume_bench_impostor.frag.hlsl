/*
 * A stand-in for the impostor's fragment shader (docs/explosion_impostor_plan.md,
 * section 4.3), for tools/volume_bench: the same texture reads and roughly the
 * same arithmetic, on placeholder data, to time it against the volume.
 *
 * Per pixel: the ray against the explosion's sphere; the 3 views' weights;
 * for each view, the card's hit point, its time flow (BC5), and fire, light
 * and light2 (BC7) at both frames; the 6-way light from the sun and the
 * ambient light; the scene depth for the soft fade. 22 texture reads.
 */

Texture2DArray<float4> g_fire : register(t0, space2);
Texture2DArray<float4> g_light : register(t1, space2);
Texture2DArray<float4> g_light2 : register(t2, space2);
Texture2DArray<float2> g_flow : register(t3, space2);
Texture2D<float> g_scene_depth : register(t4, space2);
SamplerState g_fire_sampler : register(s0, space2);
SamplerState g_light_sampler : register(s1, space2);
SamplerState g_light2_sampler : register(s2, space2);
SamplerState g_flow_sampler : register(s3, space2);
SamplerState g_depth_sampler : register(s4, space2);

cbuffer Impostor : register(b0, space3)
{
	float4 camera_pos;
	float4 camera_right;
	float4 camera_up;
	float4 camera_forward;
	/* x 2 / target width, y 2 / target height, zw 1 / target size. */
	float4 viewport;
	/* xyz the centre, w the radius. */
	float4 sphere;
	/* Per view: xyz its direction; w unused. */
	float4 view_dir[3];
	/* Per view: xy the tile's corner in its page at frame i, zw at frame i + 1 (page UV). */
	float4 tile[3];
	/* Per view: x the layer at frame i, y at frame i + 1, z the flow layer, w the tile's size in page UV. */
	float4 layer[3];
	/* xyz the sun's direction in explosion space, w the phase between the frames. */
	float4 sun;
};

float4 main(float4 position : SV_Position) : SV_Target0
{
	float2 ndc = float2(position.x * viewport.x - 1.0, 1.0 - position.y * viewport.y);
	float3 dir = normalize(camera_forward.xyz + ndc.x * camera_right.xyz + ndc.y * camera_up.xyz);
	float3 oc = camera_pos.xyz - sphere.xyz;
	float tc = -dot(oc, dir);
	float3 closest = oc + tc * dir;
	if (tc <= 0.0 || dot(closest, closest) > sphere.w * sphere.w)
		discard;

	/* The views' weights from the ray's direction (the real shader uses the octahedral grid). */
	float3 w = float3(max(dot(-dir, view_dir[0].xyz), 0.0), max(dot(-dir, view_dir[1].xyz), 0.0), max(dot(-dir, view_dir[2].xyz), 0.0)) + 1e-3;
	w /= w.x + w.y + w.z;

	float ph = sun.w;
	float4 fire = 0.0;
	float4 lit_a = 0.0;
	float2 lit_b = 0.0;
	[unroll]
	for (int v = 0; v < 3; ++v) {
		float3 n = view_dir[v].xyz;
		float3 right = normalize(cross(float3(0.0, 0.0, 1.0), n) + float3(1e-4, 0.0, 0.0));
		float3 up = cross(n, right);
		float th = -dot(oc, n) / dot(dir, n);
		float3 hit = oc + th * dir;
		float2 uv = saturate(float2(dot(hit, right), -dot(hit, up)) / (2.0 * sphere.w) + 0.5);
		float size = layer[v].w;
		float2 flow = g_flow.SampleLevel(g_flow_sampler, float3(uv, layer[v].z), 0) * 2.0 - 1.0;
		float2 ua = tile[v].xy + saturate(uv - ph * flow * 0.05) * size;
		float2 ub = tile[v].zw + saturate(uv + (1.0 - ph) * flow * 0.05) * size;
		float3 la = float3(ua, layer[v].x);
		float3 lb = float3(ub, layer[v].y);
		float4 f = lerp(g_fire.SampleLevel(g_fire_sampler, la, 0), g_fire.SampleLevel(g_fire_sampler, lb, 0), ph);
		float4 l = lerp(g_light.SampleLevel(g_light_sampler, la, 0), g_light.SampleLevel(g_light_sampler, lb, 0), ph);
		float4 l2 = lerp(g_light2.SampleLevel(g_light2_sampler, la, 0), g_light2.SampleLevel(g_light2_sampler, lb, 0), ph);
		fire += w[v] * f;
		lit_a += w[v] * l;
		lit_b += w[v] * l2.xy;
	}
	float3 s = sun.xyz;
	float sun_light = max(s.x, 0.0) * lit_a.x + max(-s.x, 0.0) * lit_a.y + max(s.y, 0.0) * lit_a.z +
					  max(-s.y, 0.0) * lit_a.w + max(s.z, 0.0) * lit_b.x + max(-s.z, 0.0) * lit_b.y;
	float ambient = 0.1 * (lit_a.x + lit_a.y + lit_a.z + lit_a.w + lit_b.x + lit_b.y);
	float3 color = fire.rgb * 4.0 + (sun_light + ambient) * float3(1.0, 0.95, 0.9);
	float alpha = fire.a;
	/* The soft fade against the scene. */
	float scene = g_scene_depth.SampleLevel(g_depth_sampler, position.xy * viewport.zw, 0);
	float fade = saturate((scene - tc + sphere.w) / (2.0 * sphere.w) + 1.0);
	return float4(color * alpha * fade, alpha * fade);
}
