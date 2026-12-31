// Passes of the port over the finished picture (runtime/src/post.h): edge smoothing of the 3D scene (FXAA or SMAA 1x) while it is copied to
// the screen, before the interface is drawn on it, and sharpening of the movies. Compiled by tools/post_shaders.py; for the Switch the
// result goes through sm2glsl.py like the shaders of the game.
float4 v_shift : register(c0);      // VS: half a pixel of the target, set by the backend (post_sizes in gpu.h)
float4 v_size : register(c1);       // VS: 1/w, 1/h, w, h of the picture in sampler 0
float4 p_size : register(c0);       // PS: the same
float4 p_color : register(c1);      // PS: colour of the quad the game wanted to draw
float4 p_more : register(c2);       // PS: x strength of the sharpening
sampler2D s0 : register(s0); sampler2D s1 : register(s1); sampler2D s2 : register(s2); sampler2D s3 : register(s3);

struct Out { float4 pos : POSITION; float2 uv : TEXCOORD0; };
Out QuadVS(float4 pos : POSITION, float2 uv : TEXCOORD0) { Out o; o.pos = float4(pos.xy + v_shift.xy, 0, 1); o.uv = uv; return o; }

// ---- FXAA: the method of Timothy Lottes' FXAA 3.11 "quality" with fewer steps along the edge
float4 At(float2 uv) { return tex2Dlod(s0, float4(uv, 0, 0)); }
float Luma(float2 uv) { return dot(At(uv).rgb, float3(0.299, 0.587, 0.114)); }
static const int kSteps = 6; static const float kStep[kSteps] = {1.0, 1.5, 2.0, 2.0, 4.0, 8.0};
float4 FxaaPS(float2 uv : TEXCOORD0) : COLOR {
  const float2 px = p_size.xy; const float4 mid = At(uv); const float m = dot(mid.rgb, float3(0.299, 0.587, 0.114));
  const float n = Luma(uv + float2(0, -px.y)), s = Luma(uv + float2(0, px.y)), w = Luma(uv + float2(-px.x, 0)), e = Luma(uv + float2(px.x, 0));
  const float hi = max(m, max(max(n, s), max(w, e))), lo = min(m, min(min(n, s), min(w, e))), range = hi - lo;
  [branch] if (range < max(0.0312, hi * 0.125)) return mid * p_color;
  const float nw = Luma(uv - px), se = Luma(uv + px), ne = Luma(uv + float2(px.x, -px.y)), sw = Luma(uv + float2(-px.x, px.y));
  const float a = saturate(abs((2 * (n + s + w + e) + nw + ne + sw + se) / 12 - m) / range), b = (3 - 2 * a) * a * a, sub = b * b * 0.6;
  const bool flat = abs(nw + sw - 2 * w) + 2 * abs(n + s - 2 * m) + abs(ne + se - 2 * e) >= abs(nw + ne - 2 * n) + 2 * abs(w + e - 2 * m) + abs(sw + se - 2 * s);
  const float l1 = flat ? n : w, l2 = flat ? s : e, g1 = abs(l1 - m), g2 = abs(l2 - m); const bool first = g1 >= g2;
  const float most = 0.25 * max(g1, g2), side = (flat ? px.y : px.x) * (first ? -1 : 1), edge = 0.5 * ((first ? l1 : l2) + m);
  const float2 across = flat ? float2(0, side) : float2(side, 0), along = flat ? float2(px.x, 0) : float2(0, px.y);
  float2 p = uv + 0.5 * across - along, q = uv + 0.5 * across + along; float ep = Luma(p) - edge, eq = Luma(q) - edge; bool dp = abs(ep) >= most, dq = abs(eq) >= most;
  [unroll] for (int i = 0; i < kSteps; ++i) {
    [branch] if (!dp) { p -= along * kStep[i]; ep = Luma(p) - edge; dp = abs(ep) >= most; }
    [branch] if (!dq) { q += along * kStep[i]; eq = Luma(q) - edge; dq = abs(eq) >= most; }
  }
  const float d1 = flat ? uv.x - p.x : uv.y - p.y, d2 = flat ? q.x - uv.x : q.y - uv.y; const bool good = ((d1 < d2 ? ep : eq) < 0) != (m < edge);
  return float4(At(uv + across * max(good ? 0.5 - min(d1, d2) / (d1 + d2) : 0, sub)).rgb, mid.a) * p_color;
}

// ---- SMAA 1x, the reference (third_party/DW6-Overhaul/src/gfx/shaders/smaa, MIT) with the settings of its medium preset
#define SMAA_RT_METRICS SIZE
#define SMAA_HLSL_3 1
#define SMAA_THRESHOLD 0.1
#define SMAA_MAX_SEARCH_STEPS 8
#define SMAA_DISABLE_DIAG_DETECTION
#define SMAA_DISABLE_CORNER_DETECTION
//SMAA.hlsl
struct Edge { float4 pos : POSITION; float2 uv : TEXCOORD0; float4 o[3] : TEXCOORD1; };
Edge EdgeVS(float4 pos : POSITION, float2 uv : TEXCOORD0) { Edge r; r.pos = float4(pos.xy + v_shift.xy, 0, 1); r.uv = uv; SMAAEdgeDetectionVS(uv, r.o); return r; }
float4 EdgePS(float2 uv : TEXCOORD0, float4 o[3] : TEXCOORD1) : COLOR { return float4(SMAALumaEdgeDetectionPS(uv, o, s0), 0, 0); }
struct Weight { float4 pos : POSITION; float2 uv : TEXCOORD0; float2 px : TEXCOORD1; float4 o[3] : TEXCOORD2; };
Weight WeightVS(float4 pos : POSITION, float2 uv : TEXCOORD0) { Weight r; r.pos = float4(pos.xy + v_shift.xy, 0, 1); r.uv = uv; SMAABlendingWeightCalculationVS(uv, r.px, r.o); return r; }
float4 WeightPS(float2 uv : TEXCOORD0, float2 px : TEXCOORD1, float4 o[3] : TEXCOORD2) : COLOR { return SMAABlendingWeightCalculationPS(uv, px, o, s0, s1, s2, 0); }
struct Mix { float4 pos : POSITION; float2 uv : TEXCOORD0; float4 o : TEXCOORD1; };
Mix MixVS(float4 pos : POSITION, float2 uv : TEXCOORD0) { Mix r; r.pos = float4(pos.xy + v_shift.xy, 0, 1); r.uv = uv; SMAANeighborhoodBlendingVS(uv, r.o); return r; }
float4 MixPS(float2 uv : TEXCOORD0, float4 o : TEXCOORD1) : COLOR { return SMAANeighborhoodBlendingPS(uv, o, s0, s1) * p_color; }

// ---- movies: contrast adaptive sharpening after AMD FidelityFX RCAS (MIT), one pass. It stops before a colour would leave the range of its
// neighbours, so edges get no halo, and it does less where the picture is only noise of the compression.
float Bright(float3 c) { return c.g + 0.5 * (c.r + c.b); }
float4 SharpPS(float2 uv : TEXCOORD0) : COLOR {
  const float4 mid = At(uv); const float3 e = mid.rgb, b = At(uv - float2(0, p_size.y)).rgb, h = At(uv + float2(0, p_size.y)).rgb, d = At(uv - float2(p_size.x, 0)).rgb, f = At(uv + float2(p_size.x, 0)).rgb;
  const float3 lo = min(min(b, d), min(f, h)), hi = max(max(b, d), max(f, h)); const float bl = Bright(b), dl = Bright(d), el = Bright(e), fl = Bright(f), hl = Bright(h);
  const float noise = saturate(abs(0.25 * (bl + dl + fl + hl) - el) / max(max(max(max(bl, dl), max(el, fl)), hl) - min(min(min(bl, dl), min(el, fl)), hl), 1.0 / 65536));
  const float3 low = min(lo, e) / max(4 * hi, 1.0 / 65536), high = (1 - max(hi, e)) / min(4 * lo - 4, -1.0 / 65536), l3 = max(-low, high);
  const float k = max(-0.1875, min(max(l3.r, max(l3.g, l3.b)), 0)) * p_more.x * (1 - 0.5 * noise);
  return float4(saturate((k * (b + d + f + h) + e) / (4 * k + 1)), mid.a) * p_color;
}
