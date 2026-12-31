// Main menu and loading screen. Both are painted by the processor into one 1280x720 picture; tools/launcher_assets.py makes the parts.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <deque>
#include <mutex>
#include <vector>
#include "launcher.h"
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

namespace {
constexpr int W = 1280, H = 720;
u32* g_px = nullptr;
float now_s() { return (float)((double)plat_ticks() / (double)plat_tick_rate()); }
u32 mix(u32 a, u32 b, float t) {
  u32 k = (u32)(std::clamp(t, 0.0f, 1.0f) * 256), r = 0xFF000000; for (u32 s = 0; s < 24; s += 8) r |= (((a >> s & 255) * (256 - k) + (b >> s & 255) * k) >> 8) << s;
  return r;
}

struct Image {
  int w = 0, h = 0; std::vector<u32> px;
  bool load(const char* name) {
    std::string p = plat_assets() + name; FILE* f = fopen(p.c_str(), "rb"); if (!f) { host_log("launcher: %s is missing", p.c_str()); return false; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET); AVPacket* k = av_packet_alloc(); bool ok = n > 0 && !av_new_packet(k, (int)n) && fread(k->data, 1, (size_t)n, f) == (size_t)n; fclose(f);
    const AVCodec* d = avcodec_find_decoder(p.find(".png") != std::string::npos ? AV_CODEC_ID_PNG : AV_CODEC_ID_MJPEG); AVCodecContext* c = d ? avcodec_alloc_context3(d) : nullptr; AVFrame* r = av_frame_alloc();
    ok = ok && c && !avcodec_open2(c, d, nullptr) && !avcodec_send_packet(c, k) && (avcodec_send_packet(c, nullptr), !avcodec_receive_frame(c, r));
    if (ok) {
      w = r->width; h = r->height; px.resize((size_t)(w * h)); SwsContext* s = sws_getContext(w, h, (AVPixelFormat)r->format, w, h, AV_PIX_FMT_BGRA, SWS_BICUBIC | SWS_ACCURATE_RND | SWS_FULL_CHR_H_INT, nullptr, nullptr, nullptr);
      if (r->color_range == AVCOL_RANGE_JPEG || d->id == AV_CODEC_ID_MJPEG) { int *it, *t, a, b, br, co, sa; sws_getColorspaceDetails(s, &it, &a, &t, &b, &br, &co, &sa); sws_setColorspaceDetails(s, sws_getCoefficients(SWS_CS_ITU601), 1, t, b, br, co, sa); }
      u8* o[4] = {(u8*)px.data()}; int l[4] = {w * 4}; sws_scale(s, r->data, r->linesize, 0, h, o, l); sws_freeContext(s);
    } else host_log("launcher: %s cannot be read", p.c_str());
    av_frame_free(&r); if (c) avcodec_free_context(&c); av_packet_free(&k); return ok;
  }
};
Image g_menu, g_sel[4], g_splash, g_bar, g_letters;
struct Glyph { int x, y, w, h, l, t, adv; }; struct Font { int size = 0, ascent = 0; Glyph g[95] = {}; } g_font[3];
enum { Big, Mid, Small };

bool load_all() {
  bool ok = g_menu.load("menu.jpg") && g_splash.load("splash.jpg") && g_bar.load("bar.png") && g_letters.load("font.png"); char n[20];
  for (int i = 0; i < 4; ++i) { snprintf(n, sizeof n, "select%d.png", i); ok = ok && g_sel[i].load(n); }
  FILE* f = fopen((plat_assets() + "font.txt").c_str(), "r"); if (!f) return false;
  for (auto& t : g_font) { ok = ok && fscanf(f, " font %d %d", &t.size, &t.ascent) == 2; for (auto& g : t.g) ok = ok && fscanf(f, "%d %d %d %d %d %d %d", &g.x, &g.y, &g.w, &g.h, &g.l, &g.t, &g.adv) == 7; }
  fclose(f); return ok && g_menu.w == W && g_menu.h == H && g_splash.w == W && g_splash.h == H;
}

// ---- painting
void box(int x, int y, int w, int h, u32 c, float a) { for (int j = std::max(y, 0); j < std::min(y + h, H); ++j) for (int i = std::max(x, 0); i < std::min(x + w, W); ++i) g_px[j * W + i] = mix(g_px[j * W + i], c, a); }
int width(const std::string& s, int f) { int w = 0; for (char c : s) if (c >= 32 && c < 127) w += g_font[f].g[c - 32].adv; return w; }
void letters(int x, int y, const std::string& s, int f, u32 c, float a) {
  for (char k : s) {
    if (k < 32 || k >= 127) continue;
    const Glyph& g = g_font[f].g[k - 32];
    for (int j = 0; j < g.h; ++j) for (int i = 0; i < g.w; ++i) {
      int px = x + g.l + i, py = y + g.t + j; u32 v = g_letters.px[(size_t)((g.y + j) * g_letters.w + g.x + i)] & 255; if (v && px >= 0 && px < W && py >= 0 && py < H) g_px[py * W + px] = mix(g_px[py * W + px], c, a * (float)v / 255);
    }
    x += g.adv;
  }
}
void text(int x, int y, const std::string& s, int f, u32 c, int align = 0, float a = 1) { if (align) x -= align == 1 ? width(s, f) / 2 : width(s, f); letters(x + 2, y + 2, s, f, 0, a * 0.7f); letters(x, y, s, f, c, a); }
constexpr u32 kGold = 0xFFF0C060, kWhite = 0xFFF4F0E6, kDim = 0xFFB8AC94;
void glow_row(int x, int y, int w, int h, float a) {        // the selected line of a panel, in the colours of the selected button
  for (int j = 0; j < h; ++j) { float t = fabsf((float)j / (float)(h - 1) - 0.5f) * 2; box(x, y + j, w, 1, mix(0xFFE89A10, 0xFF8A4A00, t * t), a * 0.85f); }
  box(x, y, w, 2, 0xFFFFE27A, a); box(x, y + h - 2, w, 2, 0xFFFFE27A, a); box(x, y, 2, h, 0xFFFFE27A, a); box(x + w - 2, y, 2, h, 0xFFFFE27A, a);
}
void panel(int x, int y, int w, int h, const char* title) {   // painted once, then only copied
  static std::vector<u32> kept; static std::string of; if (of == title) { memcpy(g_px, kept.data(), W * H * 4); return; }
  for (int i = 0; i < W * H; ++i) g_px[i] = mix(g_menu.px[(size_t)i], 0xFF080604, 0.62f);
  box(x, y, w, h, 0xFF0C0906, 0.72f); for (int e : {0, 5}) { u32 c = e ? 0xFF6A5226 : 0xFFB08C48; box(x + e, y + e, w - 2 * e, e ? 1 : 2, c, 1); box(x + e, y + h - e - 2, w - 2 * e, e ? 1 : 2, c, 1); box(x + e, y + e, e ? 1 : 2, h - 2 * e, c, 1); box(x + w - e - 2, y + e, e ? 1 : 2, h - 2 * e, c, 1); }
  text(W / 2, y + 16, title, Big, kGold, 1); box(x + 60, y + 64, w - 120, 1, 0xFFB08C48, 0.8f); kept.assign(g_px, g_px + W * H); of = title;
}

// ---- music: decoded by a thread, one second ahead
struct Music {
  std::mutex m; std::deque<i16> pcm; std::atomic<bool> stop{false}, ended{true}; std::atomic<float> goal{1}; float gain = 0;
  void play() { ended = stop = false; goal = 0.75f; if (!plat_thread([](void* p) { ((Music*)p)->run(); }, this)) ended = true; }
  void run() {
    std::string path = plat_assets() + "main-menu.mp3"; FILE* f = fopen(path.c_str(), "rb"); if (!f) { host_log("launcher: %s is missing", path.c_str()); ended = true; return; }
    AVFormatContext* c = avformat_alloc_context();
    // read through stdio: FFmpeg would take "romfs:/" for a network protocol
    AVIOContext* io = avio_alloc_context((u8*)av_malloc(1 << 16), 1 << 16, 0, f, [](void* o, u8* b, int n) { size_t k = fread(b, 1, (size_t)n, (FILE*)o); return k ? (int)k : AVERROR_EOF; }, nullptr,
      [](void* o, i64 at, int how) -> i64 { FILE* x = (FILE*)o; if (how & AVSEEK_SIZE) { long p = ftell(x); fseek(x, 0, SEEK_END); long n = ftell(x); fseek(x, p, SEEK_SET); return n; } return fseek(x, (long)at, how & 3) ? -1 : ftell(x); });
    c->pb = io; AVCodecContext* a = nullptr; SwrContext* s = nullptr; int n = -1;
    if (avformat_open_input(&c, nullptr, nullptr, nullptr) >= 0 && avformat_find_stream_info(c, nullptr) >= 0 && (n = av_find_best_stream(c, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0)) >= 0) {
      const AVCodec* d = avcodec_find_decoder(c->streams[n]->codecpar->codec_id); a = d ? avcodec_alloc_context3(d) : nullptr; AVChannelLayout two = AV_CHANNEL_LAYOUT_STEREO;
      if (!a || avcodec_parameters_to_context(a, c->streams[n]->codecpar) < 0 || avcodec_open2(a, d, nullptr) < 0 || swr_alloc_set_opts2(&s, &two, AV_SAMPLE_FMT_S16, 48000, &a->ch_layout, a->sample_fmt, a->sample_rate, 0, nullptr) < 0 || swr_init(s) < 0) n = -1;
    }
    host_log("launcher: music %s", n >= 0 ? "plays" : "cannot be played"); AVPacket* p = av_packet_alloc(); AVFrame* r = av_frame_alloc(); std::vector<i16> t; bool any = false;
    while (n >= 0 && !stop) {
      { std::unique_lock l(m); if (pcm.size() > 96000) { l.unlock(); plat_sleep_ms(20); continue; } }
      if (av_read_frame(c, p) < 0) { if (!any) break; any = false; av_seek_frame(c, -1, c->start_time == AV_NOPTS_VALUE ? 0 : c->start_time, AVSEEK_FLAG_BACKWARD); avcodec_flush_buffers(a); continue; }   // from the start again
      if (p->stream_index == n) avcodec_send_packet(a, p);
      av_packet_unref(p);
      while (avcodec_receive_frame(a, r) >= 0) {
        any = true; t.resize((size_t)swr_get_out_samples(s, r->nb_samples) * 2); u8* o = (u8*)t.data(); int k = swr_convert(s, &o, (int)t.size() / 2, (const u8**)r->extended_data, r->nb_samples);
        if (k > 0) { std::lock_guard l(m); pcm.insert(pcm.end(), t.begin(), t.begin() + k * 2); }
      }
    }
    av_frame_free(&r); av_packet_free(&p); swr_free(&s); if (a) avcodec_free_context(&a);
    avformat_close_input(&c); av_freep(&io->buffer); avio_context_free(&io); fclose(f);
    { std::lock_guard l(m); pcm.clear(); } ended = true;
  }
  void end() { stop = true; while (!ended) plat_sleep_ms(5); }
  void add(float* out, u32 frames) {
    if (ended) return;
    std::lock_guard l(m); u32 n = std::min(frames, (u32)pcm.size() / 2); float to = goal;
    for (u32 i = 0; i < n; ++i) { gain += std::clamp(to - gain, -1 / 36000.0f, 1 / 24000.0f); out[2 * i] += (float)pcm[2 * i] * gain; out[2 * i + 1] += (float)pcm[2 * i + 1] * gain; }
    pcm.erase(pcm.begin(), pcm.begin() + n * 2);
  }
} g_music;

// ---- input: all controllers count as one; a held direction repeats
struct Keys {
  u32 old = ~0u; float next = 0;
  u32 hit() {
    PadInput p[kControllers]; plat_pads(p); u32 b = 0; for (auto& q : p) b |= q.buttons | (q.ly < -0.6f ? (u32)PadInput::Up : 0u) | (q.ly > 0.6f ? (u32)PadInput::Down : 0u) | (q.lx < -0.6f ? (u32)PadInput::Left : 0u) | (q.lx > 0.6f ? (u32)PadInput::Right : 0u);
    constexpr u32 dirs = PadInput::Up | PadInput::Down | PadInput::Left | PadInput::Right; u32 h = b & ~old; float t = now_s(); old = b;
    if (h & dirs) next = t + 0.4f; else if (b & dirs && t > next) { h |= b & dirs; next = t + 0.12f; }
    return h;
  }
} g_keys;
constexpr u32 kYes = PadInput::A | PadInput::Start, kBack = PadInput::B;

// ---- the menu
void paint_menu(const float* on, float fade) {
  memcpy(g_px, g_menu.px.data(), W * H * 4); static const int y[4] = {251, 328, 404, 479};
  for (int k = 0; k < 4; ++k) if (on[k] > 0.004f) {          // the difference to the menu without a selection, so neighbours may overlap
    int a = (int)(on[k] * 256);
    for (int j = 0; j < g_sel[k].h; ++j) for (int i = 0; i < g_sel[k].w; ++i) {
      u32 s = g_sel[k].px[(size_t)(j * g_sel[k].w + i)], m = g_menu.px[(size_t)((y[k] + j) * W + i)], &d = g_px[(y[k] + j) * W + i], r = 0xFF000000;
      for (u32 c = 0; c < 24; c += 8) r |= (u32)std::clamp((int)(d >> c & 255) + (((int)(s >> c & 255) - (int)(m >> c & 255)) * a >> 8), 0, 255) << c;
      d = r;
    }
  }
  if (fade > 0) box(0, 0, W, H, 0xFF000000, fade);
}

struct Row { const char *label, *key, *help; int lo, hi, step; const char* names; };   // names: the choices from lo on, separated by |
const Row kRows[] = {
  {"Resolution", "resolution", "1080p is for the dock and costs much more GPU time.", 720, 1080, 360, "720p|1080p"},
  {"Dynamic Resolution", "dynamic_resolution", "Draws the battle a little smaller while the GPU cannot keep up with 60 fps.", 0, 1, 1, "Off|On"},
  {"Anti-Aliasing Quality", "msaa", "Used when Anti-Aliasing is on in the game's own options. 2x is lighter.", 2, 4, 2, "2x|4x"},
  {"Overhaul Mod", "mods", "New officers, PS2 battles, outfits and horses of the DW6 Overhaul mod.", 0, 1, 1, "Off|On"},
  {"Movies", "movies", "Off skips every movie.", 0, 1, 1, "Off|On"},
  {"60 fps Movies", "mod_movies", "The smoother movies of the mod, when they are in mods/movie.", 0, 1, 1, "Off|On"},
  {"Rumble", "rumble", "Strength of the vibration.", 0, 100, 10, nullptr},
  {"Invert Camera X", "invert_camera_x", "Turns the camera the other way when the stick goes left or right.", 0, 1, 1, "Off|On"},
  {"Invert Camera Y", "invert_camera_y", "Turns the camera the other way when the stick goes up or down.", 0, 1, 1, "Off|On"},
  {"Show FPS", "show_fps", "Frame rate and frame times in the corner.", 0, 1, 1, "Off|On"},
};
constexpr int kN = (int)(sizeof kRows / sizeof *kRows);
std::string value(const Row& r) {
  int v = config_int(r.key); if (!r.names) return std::to_string(v) + "%";
  std::string n = r.names; for (int k = std::clamp((v - r.lo) / r.step, 0, (r.hi - r.lo) / r.step); k; --k) n = n.substr(n.find('|') + 1);
  return n.substr(0, n.find('|'));
}
void settings() {
  int at = 0; float pulse = 0;
  for (bool open = true; open;) {
    u32 h = g_keys.hit(); if (h & PadInput::Up) at = (at + kN - 1) % kN; if (h & PadInput::Down) at = (at + 1) % kN; if (h & kBack) open = false;
    const Row& r = kRows[at]; int d = h & PadInput::Left ? -1 : h & (PadInput::Right | PadInput::A) ? 1 : 0;
    if (d) { int v = config_int(r.key) + d * r.step; bool two = r.hi - r.lo == r.step; if (two) v = config_int(r.key) == r.hi ? r.lo : r.hi; config_set(r.key, std::clamp(v, r.lo, r.hi)); }
    panel(200, 50, 880, 620, "Settings"); pulse += 0.07f;
    for (int i = 0; i < kN; ++i) {
      int y = 132 + i * 42; bool on = i == at; if (on) glow_row(240, y, 800, 38, 0.85f + 0.15f * sinf(pulse));
      text(268, y + 5, kRows[i].label, Mid, on ? kWhite : kDim); text(960, y + 5, value(kRows[i]), Mid, on ? kWhite : kDim, 1); if (on) { text(898, y + 5, "<", Mid, kWhite, 1); text(1022, y + 5, ">", Mid, kWhite, 1); }
    }
    text(W / 2, 576, r.help, Small, kWhite, 1); text(W / 2, 624, "Up / Down  Select      Left / Right  Change      B  Back", Small, kGold, 1); screen_show(true);
  }
  config_save();
}
void paragraph(int y, const std::string& s) { for (size_t i = 0; i < s.size();) { size_t e = std::min(s.find('\n', i), s.size()); text(W / 2, y, s.substr(i, e - i), Mid, kWhite, 1); y += 36; i = e + 1; } }
void update() {
  update_check(); bool done = false, bad = false; float pulse = 0;
  for (;;) {
    Update u = update_now(); u32 h = g_keys.hit(); bool busy = u.state == Update::Checking || u.state == Update::Loading; const char* keys = busy ? "" : "B  Back"; std::string t;
    if (u.state == Update::Ready && !done && !bad) {
      panel(200, 170, 880, 380, "Update Game"); paragraph(320, "Installing " + u.tag + " ...\nDo not switch the console off."); screen_show(true); g_music.end(); (plat_install(u.text) ? done : bad) = true; continue;
    }
    if (done) { t = "Version " + u.tag + " is installed.\nThe game closes now. Open it again to use it."; keys = "A  Close"; if (h & (kYes | kBack)) plat_exit(0); }
    else if (bad) { t = "The new file could not be put in place.\nThe installed version was kept. Details are in dw6-nx.log."; keys = "A  Close"; if (h & (kYes | kBack)) plat_exit(0); }   // its pictures and shaders are closed already
    else switch (u.state) {
      case Update::Checking: t = "Looking for a new version ..."; break;
      case Update::Latest: t = "Version " DW6_VERSION " is installed.\nThat is the newest version."; break;
      case Update::Newer: { char s[40]; snprintf(s, sizeof s, " (%.1f MB)", (double)u.total / 1048576); t = "Installed: " DW6_VERSION "\nAvailable: " + u.tag + s; keys = "A  Download and Install      B  Back"; if (h & kYes) update_load();
        break; }
      case Update::Loading: { char s[64]; snprintf(s, sizeof s, "Downloading %.1f of %.1f MB", (double)u.done / 1048576, (double)u.total / 1048576); t = s; break; }
      default: t = u.text; keys = "A  Try Again      B  Back"; if (h & kYes) update_check();
    }
    if (h & kBack && !busy) return;
    panel(200, 170, 880, 380, "Update Game"); paragraph(u.state == Update::Failed ? 272 : 312, t); pulse += 0.07f;
    if (u.state == Update::Loading) { float p = u.total ? (float)((double)u.done / (double)u.total) : 0; box(340, 390, 600, 18, 0xFF000000, 0.7f); box(342, 392, (int)(596 * p), 14, 0xFFE89A10, 0.85f + 0.15f * sinf(pulse)); }
    text(W / 2, 502, keys, Small, kGold, 1); screen_show(true);
  }
}

// ---- loading screen
constexpr int kX0 = 168, kX1 = 1109, kY = 648;
std::atomic<bool> g_loading{false}, g_own{false}, g_leave{false}; float g_since = 0, g_part = 0;
void paint_splash(float part, float fade) {
  memcpy(g_px, g_splash.px.data(), W * H * 4); int end = kX0 + (int)((float)(kX1 - kX0) * std::clamp(part, 0.0f, 1.0f));
  for (int j = 0; j < g_bar.h; ++j) for (int x = kX0; x < end; ++x) g_px[(kY + j) * W + x] = g_bar.px[(size_t)(j * g_bar.w + (x < kX0 + 16 ? x - kX0 : std::max(16, g_bar.w - end + x)))];   // the rounded cap stays on the left, the bright spot at the end
  if (fade > 0) box(0, 0, W, H, 0xFF000000, fade);
}
// Nobody can say how far the game is, only how long it takes: close to even up to there, then slower and slower, never full.
float expected(float t) { constexpr float usual = 8.0f; float p = t / usual; return p < 0.8f ? p : 0.8f + 0.18f * (1 - expf(-(p - 0.8f) / 0.18f)); }
}  // namespace

bool launcher_loading() { return g_loading; }
void launcher_mix(float* out, u32 frames) { g_music.add(out, frames); }
void launcher_frame() { if (!g_loading) return; float t = now_s() - g_since; g_part = std::max(g_part, expected(t)); paint_splash(g_part, 1 - t / 0.4f); screen_draw(true); }
void launcher_handoff() { g_leave = true; while (g_own) plat_sleep_ms(1); }
void launcher_done() {
  if (!g_loading) return;
  g_music.goal = 0; float from = g_part, t0 = now_s(), t;
  while ((t = now_s() - t0) < 0.45f) { paint_splash(from + (1 - from) * std::min(1.0f, t / 0.35f), 0); screen_show(true); }
  for (t0 = now_s(); (t = now_s() - t0) < 0.45f;) { paint_splash(1, t / 0.4f); screen_show(true); }
  paint_splash(1, 1); screen_show(true); g_loading = false; g_music.stop = true; host_log("launcher: loading took %.1f s", (double)(now_s() - g_since));
  for (Image* i : {&g_menu, &g_splash, &g_bar, &g_letters, &g_sel[0], &g_sel[1], &g_sel[2], &g_sel[3]}) std::vector<u32>().swap(i->px);
  screen_close(); g_px = nullptr;
}
void launcher_run() {
#ifndef __SWITCH__
  if (!getenv("DW6_LAUNCHER")) return;     // PC sessions start the game at once
#endif
  av_log_set_level(AV_LOG_ERROR);
  if (!load_all() || !(g_px = screen_open())) { host_log("launcher: skipped"); return; }
  g_music.play(); int at = 0; float on[4] = {}, pulse = 0, t0 = now_s(), leave = 0;
  for (;;) {
    float t = now_s(); u32 h = leave > 0 ? 0 : g_keys.hit(); if (h & PadInput::Up) at = (at + 3) % 4; if (h & PadInput::Down) at = (at + 1) % 4;
    if (h & kYes) { if (at == 0) leave = t; else if (at == 1) settings(); else if (at == 2) update(); else { host_log("launcher: exit"); plat_exit(0); } }
    pulse += 0.07f; for (int k = 0; k < 4; ++k) { float to = k == at ? 0.92f + 0.08f * sinf(pulse) : 0; on[k] += (to - on[k]) * 0.35f; }
    float fade = leave > 0 ? (t - leave) / 0.35f : 1 - (t - t0) / 0.5f; paint_menu(on, fade); screen_show(true); if (leave > 0 && fade >= 1) break;
  }
  host_log("launcher: start"); g_since = now_s(); g_loading = g_own = true;
  if (!plat_thread([](void*) { while (!g_leave) { float t = now_s() - g_since; g_part = expected(t); paint_splash(g_part, 1 - t / 0.4f); screen_show(true); } g_own = false; }, nullptr)) g_own = false;
}
