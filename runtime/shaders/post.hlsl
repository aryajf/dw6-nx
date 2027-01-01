// Passes of the port over the finished picture (runtime/src/post.h): edge smoothing of the 3D scene (FXAA or SMAA 1x) while it is copied to
// the screen, before the interface is drawn on it, and sharpening of the movies. Compiled by tools/post_shaders.py; for the Switch the
// result goes through sm2glsl.py like the shaders of the game.
float4 v_shift : register(c0);      // VS: half a pixel of the target, set by the backend (post_sizes in gpu.h)
float4 v_size : register(c1);       // VS: 1/w, 1/h, w, h of the picture in sampler 0
float4 p_size : register(c0);       // PS: the same
float4 p_color : register(c1);      // PS: colour of the quad the game wanted to draw
float4 p_more : register(c2);       // PS: x strength of the sharpening, for the scene only while it is smaller than the screen
sampler2D s0 : register(s0); sampler2D s1 : register(s1); sampler2D s2 : register(s2); sampler2D s3 : register(s3);

struct Out { float4 pos : POSITION; float2 uv : TEXCOORD0; };
Out QuadVS(float4 pos : POSITION, float2 uv : TEXCOORD0) { Out o; o.pos = float4(pos.xy + v_shift.xy, 0, 1); o.uv = uv; return o; }

float4 At(float2 uv) { return tex2Dlod(s0, float4(uv, 0, 0)); }
// A scene that is smaller than the screen gets its fine lines back while it is enlarged: RCAS as in SharpPS, without its noise test and with
// its limit from the green alone: a third of the work, and this runs for every point of the screen
float3 Crisp(float2 uv, float3 e) {
  const float3 b = At(uv - float2(0, p_size.y)).rgb, h = At(uv + float2(0, p_size.y)).rgb, d = At(uv - float2(p_size.x, 0)).rgb, f = At(uv + float2(p_size.x, 0)).rgb;
  const float lo = min(min(b.g, d.g), min(f.g, h.g)), hi = max(max(b.g, d.g), max(f.g, h.g));
  const float k = clamp(max(-min(lo, e.g) / max(4 * hi, 1.0 / 4096), (1 - max(hi, e.g)) / min(4 * lo - 4, -1.0 / 4096)), -0.1875, 0) * p_more.x; return saturate((k * (b + d + f + h) + e) / (4 * k + 1));
}

// ---- FXAA: the short version of Timothy Lottes' FXAA 3.11 (the one for consoles): five pictures points decide, four more along the edge smooth it
float Luma(float2 uv) { return dot(At(uv).rgb, float3(0.299, 0.587, 0.114)); }
float4 FxaaPS(float2 uv : TEXCOORD0) : COLOR {
  const float2 px = p_size.xy; const float3 grey = float3(0.299, 0.587, 0.114); const float4 mid = At(uv); const float m = dot(mid.rgb, grey);
  const float nw = Luma(uv - 0.5 * px), se = Luma(uv + 0.5 * px), ne = Luma(uv + float2(0.5, -0.5) * px) + 1.0 / 384, sw = Luma(uv + float2(-0.5, 0.5) * px);
  const float hi = max(max(nw, ne), max(sw, se)), lo = min(min(nw, ne), min(sw, se));
  [branch] if (max(hi, m) - min(lo, m) < max(0.04, hi * 0.125)) { [branch] if (p_more.x > 0) return float4(Crisp(uv, mid.rgb), mid.a) * p_color; return mid * p_color; }
  const float a = sw - ne, b = se - nw; const float2 dir = normalize(float2(a + b, a - b)), far = clamp(dir / (min(abs(dir.x), abs(dir.y)) * 8), -2, 2);
  const float3 near = At(uv - 0.5 * dir * px).rgb + At(uv + 0.5 * dir * px).rgb, wide = 0.25 * (near + At(uv - 2 * far * px).rgb + At(uv + 2 * far * px).rgb); const float l = dot(wide, grey);
  return float4(l < min(lo, m) || l > max(hi, m) ? 0.5 * near : wide, mid.a) * p_color;
}

// ---- SMAA 1x, the reference (third_party/DW6-Overhaul/src/gfx/shaders/smaa, MIT) with the settings of its medium preset, but the short search
// of the low one: with the long one the program for the Switch has 37,000 instructions
#define SMAA_RT_METRICS SIZE
#define SMAA_HLSL_3 1
#define SMAA_THRESHOLD 0.1
#define SMAA_MAX_SEARCH_STEPS 4
#define SMAA_DISABLE_DIAG_DETECTION
#define SMAA_DISABLE_CORNER_DETECTION
//SMAA.hlsl
// The neighbours are worked out for each point and, for the weights, only where there is an edge at all: values handed over from the vertices cost
// the Switch more than these sums.
float4 EdgePS(float2 uv : TEXCOORD0) : COLOR { float4 o[3]; SMAAEdgeDetectionVS(uv, o); return float4(SMAALumaEdgeDetectionPS(uv, o, s0), 0, 0); }
float4 WeightPS(float2 uv : TEXCOORD0) : COLOR {
  float4 w = 0; [branch] if (dot(tex2Dlod(s0, float4(uv, 0, 0)).rg, 1) > 0) { float4 o[3]; float2 px; SMAABlendingWeightCalculationVS(uv, px, o); w = SMAABlendingWeightCalculationPS(uv, px, o, s0, s1, s2, 0); } return w;
}
// SMAANeighborhoodBlendingPS of the reference; what it leaves alone, nearly everything, is sharpened in the same branch
float4 MixPS(float2 uv : TEXCOORD0) : COLOR {
  float4 a; a.x = tex2D(s1, uv + float2(p_size.x, 0)).a; a.y = tex2D(s1, uv + float2(0, p_size.y)).g; a.wz = tex2D(s1, uv).xz; float4 c;
  [branch] if (dot(a, 1) < 1e-5) { c = At(uv); [branch] if (p_more.x > 0) c.rgb = Crisp(uv, c.rgb); }
  else {
    const bool h = max(a.x, a.z) > max(a.y, a.w); const float4 to = h ? float4(a.x, 0, a.z, 0) : float4(0, a.y, 0, a.w); float2 w = h ? a.xz : a.yw; w /= dot(w, 1);
    const float4 at = to * float4(p_size.xy, -p_size.xy) + uv.xyxy; c = w.x * At(at.xy) + w.y * At(at.zw);
  }
  return c * p_color;
}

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

// ---- the last of the light passes: scene * c17 + glow * c16, as in the game. The glow is a small picture; four samples between its points
// give the smooth curve of a cubic B-spline over 4 x 4 of them. Half a step of noise replaces the bands of 8 bits.
float4 g_glow : register(c16); float4 g_scene : register(c17);
float4 g_small : register(c30);     // w, h, 1/w, 1/h of the glow
float4 g_screen : register(c31);    // w, h of the target; 1/w, 1/h of the scene
float4 g_crisp : register(c29);     // x strength of the sharpening
// The same as Crisp, but for the points of the scene before it is enlarged: half as many of them as on the screen
float3 Sharper(float2 uv, float3 e) {
  const float3 b = tex2D(s0, uv - float2(0, g_screen.w)).rgb, h = tex2D(s0, uv + float2(0, g_screen.w)).rgb, d = tex2D(s0, uv - float2(g_screen.z, 0)).rgb, f = tex2D(s0, uv + float2(g_screen.z, 0)).rgb;
  const float lo = min(min(b.g, d.g), min(f.g, h.g)), hi = max(max(b.g, d.g), max(f.g, h.g));
  const float k = clamp(max(-min(lo, e.g) / max(4 * hi, 1.0 / 4096), (1 - max(hi, e.g)) / min(4 * lo - 4, -1.0 / 4096)), -0.1875, 0) * g_crisp.x; return saturate((k * (b + d + f + h) + e) / (4 * k + 1));
}
float4 Glow(float2 uv, bool crisp) {
  const float2 p = uv * g_small.xy - 0.5, f = frac(p), i = p - f + 0.5, g = 1 - f, f2 = f * f, a = g * g * g / 6, d = f2 * f / 6, b = 2.0 / 3 - f2 + 3 * d, hi = 1 - a - b;
  const float2 lo = a + b, u = (i - 1 + b / lo) * g_small.zw, v = (i + 1 + d / hi) * g_small.zw;
  const float4 glow = lerp(lerp(tex2D(s2, v), tex2D(s2, float2(u.x, v.y)), lo.x), lerp(tex2D(s2, float2(v.x, u.y)), tex2D(s2, u), lo.x), lo.y), scene = tex2D(s0, uv);
  const float3 e = crisp ? Sharper(uv, scene.rgb) : scene.rgb;
  const float noise = frac(52.9829189 * frac(dot(uv * g_screen.xy, float2(0.06711056, 0.00583715)))) - 0.5;
  return min(g_glow.x * glow + float4(e * g_scene.x, scene.a) + noise / 255, 1);
}
float4 GlowPS(float2 uv : TEXCOORD0) : COLOR { return Glow(uv, false); }
float4 CrispGlowPS(float2 uv : TEXCOORD0) : COLOR { return Glow(uv, true); }
