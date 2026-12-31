// The game's movies. It plays WMV files through a DirectShow filter graph of its own making: file reader -> decoder -> a renderer
// inside the game that copies pictures into a texture. This file stands in for the graph; FFmpeg decodes, two threads work ahead.
#include <condition_variable>
#include <deque>
#include <mutex>
#include "host.h"
#include "launcher.h"
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

bool d3d9_swap_level(u32 texture, u32* mem, u32 w, u32 h);   // d3d9.cpp: exchanges the memory of a 32-bit texture

namespace {
constexpr u32 E_FAIL_ = 0x80004005, E_ABORT_ = 0x80004004, NOINTERFACE = 0x80004002;
struct Movie {
  FILE* file = nullptr; AVIOContext* io = nullptr; AVFormatContext* fmt = nullptr; AVCodecContext *vc = nullptr, *ac = nullptr; SwrContext* swr = nullptr; SwsContext* sws = nullptr;
  int vs = -1, as = -1; u32 w = 0, h = 0; i64 start = 0;
  std::mutex m; std::condition_variable cv; bool quit = false, end_read = false, drained = false, end_video = false; int running = 0; i64 seek = -1; u32 epoch = 0;
  std::deque<std::pair<AVFrame*, u32>> raw;                          // decoded pictures and the seek they belong to
  std::deque<AVPacket*> waiting;                                     // pictures not decoded yet: the file holds the sound up to six seconds behind them
  struct Picture { u32 mem; i64 at; }; std::deque<Picture> ready; std::vector<u32> spare;   // at: 100 ns units
  std::deque<i16> sound; i64 sound_at = 0;                           // sound_at: samples played or skipped so far
  i64 clock = 0; u64 last = 0; bool play = false, told = false; float volume = 1;
  u32 shown = 0, late = 0; u64 heard = 0, cut = 0, dry = 0;   // samples played, dropped as too late, missing
  std::string name;

  static int read(void* p, u8* b, int n) { size_t k = fread(b, 1, (size_t)n, ((Movie*)p)->file); return k ? (int)k : AVERROR_EOF; }
  static i64 seek_file(void* p, i64 o, int whence) {
    FILE* f = ((Movie*)p)->file;
    if (whence & AVSEEK_SIZE) { long at = ftell(f); fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, at, SEEK_SET); return n; }
    return fseek(f, (long)o, whence & 3) ? -1 : ftell(f);
  }
  // The Switch has a video decoder of its own that knows the format of these files. The processor then only converts the colours.
  static AVBufferRef* hardware() {
    static AVBufferRef* dev = nullptr; static bool tried = false; if (tried) return broken ? nullptr : dev;
    tried = true;
#ifdef __SWITCH__
    if (config_int("movie_hardware")) { int e = av_hwdevice_ctx_create(&dev, AV_HWDEVICE_TYPE_NVTEGRA, nullptr, nullptr, 0); if (e < 0) dev = nullptr; host_log("movie: hardware decoder %s (%d)", dev ? "ready" : "not available", e); }
#endif
    return dev;
  }
  static inline bool broken = false;
#ifdef __SWITCH__
  static AVPixelFormat pick(AVCodecContext* c, const AVPixelFormat* f) {   // asked again without the hardware format when that cannot be set up
    for (auto* p = f; *p != AV_PIX_FMT_NONE; ++p) if (*p == AV_PIX_FMT_NVTEGRA) return *p;
    if (c->hw_device_ctx && !broken) { broken = true; host_log("movie: the hardware decoder refused this file"); }
    return avcodec_default_get_format(c, f);
  }
#endif
  // A decoded picture in normal memory, or nullptr.
  AVFrame* fetch(AVFrame* f) {
    if (!f->hw_frames_ctx) return av_frame_clone(f);
    AVFrame* s = av_frame_alloc(); int e = av_hwframe_transfer_data(s, f, 0); if (e >= 0) { av_frame_copy_props(s, f); return s; }
    if (!broken) { broken = true; host_log("movie: no picture from the hardware decoder (%d)", e); }
    av_frame_free(&s); return nullptr;
  }
  static AVCodecContext* codec(AVStream* s) {
    const AVCodec* d = avcodec_find_decoder(s->codecpar->codec_id); if (!d) return nullptr;
    AVCodecContext* c = avcodec_alloc_context3(d); c->pkt_timebase = s->time_base;
    if (AVBufferRef* hw = s->codecpar->codec_type == AVMEDIA_TYPE_VIDEO ? hardware() : nullptr) {
      c->hw_device_ctx = av_buffer_ref(hw);
#ifdef __SWITCH__
      c->get_format = pick;
#endif
    }
    if (avcodec_parameters_to_context(c, s->codecpar) < 0 || avcodec_open2(c, d, nullptr) < 0) { avcodec_free_context(&c); return nullptr; }
    return c;
  }
  bool open(const std::string& path) {
    name = path.substr(path.find_last_of("/\\") + 1); if (!config_int("movies") || getenv("DW6_NOMOVIE")) return false;
    if (!(file = fopen(path.c_str(), "rb"))) { host_log("movie: %s is missing", path.c_str()); return false; }
    static bool quiet = (av_log_set_level(AV_LOG_ERROR), true); (void)quiet;
    io = avio_alloc_context((u8*)av_malloc(1 << 18), 1 << 18, 0, this, read, nullptr, seek_file); fmt = avformat_alloc_context(); fmt->pb = io;
    if (avformat_open_input(&fmt, nullptr, nullptr, nullptr) < 0 || avformat_find_stream_info(fmt, nullptr) < 0) { host_log("movie: %s cannot be read", name.c_str()); return false; }
    vs = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0); as = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (vs < 0 || !(vc = codec(fmt->streams[vs]))) { host_log("movie: %s has no usable picture", name.c_str()); return false; }
    if (as >= 0) ac = codec(fmt->streams[as]);
    if (ac) { AVChannelLayout two = AV_CHANNEL_LAYOUT_STEREO; if (swr_alloc_set_opts2(&swr, &two, AV_SAMPLE_FMT_S16, 48000, &ac->ch_layout, ac->sample_fmt, ac->sample_rate, 0, nullptr) < 0 || swr_init(swr) < 0) { swr_free(&swr); avcodec_free_context(&ac); } }
    w = (u32)vc->width; h = (u32)vc->height; start = fmt->start_time == AV_NOPTS_VALUE ? 0 : fmt->start_time * 10;
    for (int i = 0; i < 4; ++i) if (u32 p = guest_alloc(w * h * 4, 64)) spare.push_back(p);
    host_log("movie: %s, %s %ux%u, %s", name.c_str(), avcodec_get_name(vc->codec_id), w, h, ac ? avcodec_get_name(ac->codec_id) : "no sound"); return w && h && !spare.empty();
  }
  void launch() { running = 2; plat_thread([](void* p) { ((Movie*)p)->reader(); }, this); plat_thread([](void* p) { ((Movie*)p)->painter(); }, this); }
  i64 time_of(AVFrame* f, int s) { i64 t = f->best_effort_timestamp; return t == AV_NOPTS_VALUE ? 0 : av_rescale_q(t, fmt->streams[s]->time_base, AVRational{1, 10000000}) - start; }

  bool want_sound() const { return ac && !end_read && sound.size() / 2 < 48000 && waiting.size() < 900; }
  void reader() {                          // file -> decoded pictures and sound
    AVPacket* p = av_packet_alloc(); AVFrame* f = av_frame_alloc(); std::vector<i16> pcm; u32 mine = 0; bool skipping = false;
    for (;;) {
      bool done = false; AVPacket* v = nullptr;
      {
        std::unique_lock l(m); cv.wait(l, [&] { return quit || seek >= 0 || (raw.size() < 4 && !drained) || want_sound(); });
        if (quit) break;
        if (seek >= 0) {
          i64 to = seek; seek = -1; mine = ++epoch; for (auto& r : raw) av_frame_free(&r.first);
          raw.clear(); for (auto& r : ready) spare.push_back(r.mem);
          ready.clear(); sound.clear(); sound_at = to * 48 / 10000; for (auto& q : waiting) av_packet_free(&q);
          waiting.clear(); end_read = drained = end_video = told = false; l.unlock();
          av_seek_frame(fmt, -1, (to + start) / 10, AVSEEK_FLAG_BACKWARD); avcodec_flush_buffers(vc); if (ac) avcodec_flush_buffers(ac); continue;
        }
        if (raw.size() < 4 && !drained) { if (!waiting.empty()) { v = waiting.front(); waiting.pop_front(); } else done = end_read; }
      }
      if (v || done) {
        if (v) {                             // every picture builds on the one before: when decoding is too slow, go on at a later full one
          i64 at = v->pts == AV_NOPTS_VALUE ? 0 : av_rescale_q(v->pts, fmt->streams[vs]->time_base, AVRational{1, 10000000}) - start, now; { std::lock_guard l(m); now = clock; }
          if (v->flags & AV_PKT_FLAG_KEY) skipping = v->pts != AV_NOPTS_VALUE && at + 5000000 < now;
          if (skipping) { av_packet_free(&v); std::lock_guard l(m); ++late; continue; }
        }
        avcodec_send_packet(vc, v); av_packet_free(&v);
        while (avcodec_receive_frame(vc, f) >= 0) { AVFrame* s = fetch(f); av_frame_unref(f); if (!s) continue; std::lock_guard l(m); raw.push_back({s, mine}); cv.notify_all(); }
        if (done) { std::lock_guard l(m); drained = true; cv.notify_all(); }
        continue;
      }
      done = av_read_frame(fmt, p) < 0;
      if (!done && p->stream_index == vs) { std::lock_guard l(m); waiting.push_back(av_packet_clone(p)); }
      if (ac && (done || p->stream_index == as)) {
        avcodec_send_packet(ac, done ? nullptr : p);
        while (avcodec_receive_frame(ac, f) >= 0) {
          pcm.resize((size_t)(swr_get_out_samples(swr, f->nb_samples) * 2)); u8* o = (u8*)pcm.data(); int n = swr_convert(swr, &o, (int)pcm.size() / 2, (const u8**)f->extended_data, f->nb_samples);
          std::lock_guard l(m); if (n > 0) sound.insert(sound.end(), pcm.begin(), pcm.begin() + n * 2);
          av_frame_unref(f);
        }
      }
      av_packet_unref(p); if (done) { std::lock_guard l(m); end_read = true; cv.notify_all(); }
    }
    av_frame_free(&f); av_packet_free(&p); std::lock_guard l(m); --running; cv.notify_all();
  }
  void painter() {                         // decoded pictures -> BGRA, bottom row first like the game's renderer writes them
    for (;;) {
      AVFrame* f; u32 of, to; i64 now;
      {
        std::unique_lock l(m); cv.wait(l, [&] { return quit || (!raw.empty() && !spare.empty()) || (raw.empty() && drained && !end_video); });
        if (quit) break;
        if (raw.empty()) { end_video = true; continue; }
        f = raw.front().first; of = raw.front().second; raw.pop_front(); to = spare.back(); spare.pop_back(); now = clock; cv.notify_all();
      }
      i64 at = time_of(f, vs); bool use = at + 1000000 > now;          // more than 0.1 s behind: only the next ones matter
      if (use) {
        sws = sws_getCachedContext(sws, f->width, f->height, (AVPixelFormat)f->format, (int)w, (int)h, AV_PIX_FMT_BGRA, SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);
        u8* d[4] = {g_mem + to + (size_t)(h - 1) * w * 4}; int st[4] = {-(int)(w * 4)}; use = sws && sws_scale(sws, f->data, f->linesize, 0, f->height, d, st) > 0;
      }
      av_frame_free(&f); std::lock_guard l(m);
      if (use && of == epoch) ready.push_back({to, at}); else { spare.push_back(to); if (of == epoch) ++late; }
      cv.notify_all();
    }
    std::lock_guard l(m); --running; cv.notify_all();
  }
  void rewind(i64 to) { std::lock_guard l(m); seek = std::max<i64>(to, 0); clock = seek; last = 0; told = false; cv.notify_all(); }
  // Called by the game once per frame. Returns true when the end has just been reached.
  bool tick(u32 texture) {
    u32 give = 0; bool fresh = false, ended = false;
    {
      std::lock_guard l(m); u64 t = plat_ticks(); if (seek >= 0) return false;
      if (play && last && !(!shown && ((ready.empty() && !end_video) || (sound.empty() && want_sound())))) clock += std::min<i64>((i64)((double)(t - last) * 1e7 / (double)plat_tick_rate()), 2500000);   // the console may have slept in between
      last = t;
      while (!ready.empty() && ready.front().at <= clock) { if (fresh) { spare.push_back(give); ++late; } give = ready.front().mem; ready.pop_front(); fresh = true; ++shown; }
      if (play && !told && end_video && ready.empty() && raw.empty()) told = ended = true;
    }
    if (fresh) { d3d9_swap_level(texture, &give, w, h); std::lock_guard l(m); spare.push_back(give); }
    if (fresh || ended) cv.notify_all();
    return ended;
  }
  void mix(float* out, u32 frames) {
    std::lock_guard l(m); if (!play || seek >= 0) return;
    i64 want = clock * 48 / 10000, off = want - sound_at;                 // keep the sound within 0.1 s of the picture
    if (off > 4800) { size_t k = std::min((size_t)off, sound.size() / 2); sound.erase(sound.begin(), sound.begin() + (long)k * 2); sound_at += (i64)k; cut += k; }
    if (off < -4800) return;
    size_t n = std::min<size_t>(frames, sound.size() / 2); for (size_t i = 0; i < n * 2; ++i) out[i] += (float)sound[i] * volume;
    sound.erase(sound.begin(), sound.begin() + (long)n * 2); sound_at += (i64)n; heard += n; dry += frames - n;
  }
  ~Movie() {
    { std::unique_lock l(m); quit = true; cv.notify_all(); cv.wait(l, [&] { return !running; }); }
    host_log("movie: %s ends, %u pictures shown, %u too late; sound: %llu samples played, %llu too late, %llu missing, volume %.3f", name.c_str(), shown, late, (unsigned long long)heard, (unsigned long long)cut, (unsigned long long)dry, volume);
    for (auto& r : raw) av_frame_free(&r.first);
    for (auto& q : waiting) av_packet_free(&q);
    for (auto& r : ready) guest_free(r.mem);
    for (u32 p : spare) guest_free(p);
    sws_freeContext(sws); swr_free(&swr); avcodec_free_context(&vc); avcodec_free_context(&ac); avformat_close_input(&fmt); if (io) { av_freep(&io->buffer); avio_context_free(&io); } if (file) fclose(file);
  }
};

// ---- the graph as the game sees it: one object with several interfaces, each a vtable pointer with the count shared
struct Graph { u32 refs = 1, renderer = 0; std::string path; Movie* movie = nullptr; };
Graph* g_graph; std::mutex g_play; Movie* g_playing;                    // g_play guards g_playing against the audio thread
enum { BUILDER, CONTROL, SEEKING, EVENTS, AUDIO, READER, SOURCE, PIN, KINDS }; u32 g_itf[KINDS];
u32 ok(Args) { return 0; }
u32 fail(Args) { return E_FAIL_; }
Movie* movie() { return g_graph ? g_graph->movie : nullptr; }
u32 com_call(u32 obj, u32 slot, std::initializer_list<u32> a) { return guest_call(rd<u32>(rd<u32>(obj) + 4 * slot), a); }
void stop() { if (!g_graph || !g_graph->movie) return; { std::lock_guard l(g_play); g_playing = nullptr; } delete g_graph->movie; g_graph->movie = nullptr; }
u32 addref(Args) { return g_graph ? ++g_graph->refs : 1; }
u32 release(Args) {
  if (!g_graph) return 0;
  if (u32 n = --g_graph->refs) return n;
  Graph* g = g_graph; stop(); g_graph = nullptr; if (g->renderer) com_call(g->renderer, 2, {g->renderer}); delete g; return 0;
}
u32 query(Args a) {
  int k = -1;
  switch (rd<u32>(a(1))) { case 0: case 0x56A8689F: case 0x56A868A9: k = BUILDER; break; case 0x56A868B1: k = CONTROL; break; case 0x36B73880: k = SEEKING; break; case 0x56A868B6: case 0x56A868C0: k = EVENTS; break; case 0x56A868B3: k = AUDIO; break; }
  wr<u32>(a(2), k < 0 ? 0 : g_itf[k]); if (k < 0) return NOINTERFACE; addref(a); return 0;
}
u32 query_reader(Args a) { bool src = rd<u32>(a(1)) == 0x56A868A6; wr<u32>(a(2), g_itf[src ? SOURCE : READER]); return 0; }
u32 one(Args) { return 1; }

std::string movie_file(const std::string& name) {     // mods/movie/<name>, 60 pictures per second, takes the place of movie/<name>. Too much for the processor of the Switch alone.
  size_t k = name.find_last_of("/\\"); std::string own = plat_root() + "mods/movie/" + name.substr(k == std::string::npos ? 0 : k + 1);
#ifdef __SWITCH__
  if (!Movie::hardware()) return file_path(name);
#endif
  if (config_int("mods") && config_int("mod_movies")) if (FILE* f = fopen(own.c_str(), "rb")) { fclose(f); return own; }
  return file_path(name);
}
std::string host_path_of(u32 wide) { std::string s; for (u32 i = 0; u16 ch = rd<u16>(wide + 2 * i); ++i) s += ch < 128 ? (char)ch : '?'; return s; }
u32 connect(Args) {                        // the reader's output meets the renderer: open the file, tell the renderer the picture size
  if (!g_graph || !g_graph->renderer || g_graph->path.empty()) return E_FAIL_;
  stop(); Movie* m = new Movie; if (!m->open(g_graph->path)) { delete m; return E_FAIL_; }
  static u32 type = 0; if (!type) type = guest_alloc(256);
  wr<u32>(type + 0x44, type + 128); wr<u32>(type + 128 + 0x34, m->w); wr<u32>(type + 128 + 0x38, m->h);
  u32 r = g_graph->renderer - 0xC; Cpu* c = &cur_thread()->cpu; c->ecx = r; u32 e = guest_call(0x622570, {type});   // CVideoTextureRenderer::SetMediaType, creates the texture
  if (e >> 31) { host_log("movie: no texture (%x)", e); delete m; return e; }
  launcher_done(); m->launch(); g_graph->movie = m; { std::lock_guard l(g_play); g_playing = m; } return 0;
}
u32 texture() { u32 t = g_graph && g_graph->renderer ? rd<u32>(g_graph->renderer - 0xC + 0x160) : 0; return t ? rd<u32>(t + 8) : 0; }
u32 set_play(bool on) { if (Movie* m = movie()) { std::lock_guard l(m->m); m->play = on; m->last = 0; } return 0; }

void build() {
  if (g_itf[0]) return;
  auto make = [](const char* n, std::vector<ComMethod> m, u32 total) {
    while (m.size() < total) m.push_back({"?", 1, nullptr});
    u32 t = guest_alloc((u32)m.size() * 4), o = guest_alloc(16); for (u32 i = 0; i < m.size(); ++i) wr<u32>(t + 4 * i, host_register((std::string(n) + "::" + (m[i].name[0] == '?' ? std::to_string(i) : m[i].name)).c_str(), m[i].fn, m[i].nargs));
    wr<u32>(o, t); return o; };
  ComMethod q{"QueryInterface", 3, query}, ad{"AddRef", 1, addref}, re{"Release", 1, release}, none{"?", 1, nullptr};
  g_itf[BUILDER] = make("GraphBuilder", {q, ad, re, {"AddFilter", 3, [](Args a) -> u32 { if (g_graph && a(1) != g_itf[READER] && !g_graph->renderer) { g_graph->renderer = a(1); com_call(a(1), 1, {a(1)}); } return 0; }}, {"RemoveFilter", 2, ok}, {"EnumFilters", 2, fail}, {"FindFilterByName", 3, fail},
    {"ConnectDirect", 4, fail}, {"Reconnect", 2, fail}, {"Disconnect", 2, ok}, {"SetDefaultSyncSource", 1, ok}, {"Connect", 3, connect}, {"Render", 2, connect}, {"RenderFile", 3, fail}, {"AddSourceFilter", 4, fail}, {"SetLogFile", 2, ok}, {"Abort", 1, ok}, {"ShouldOperationContinue", 1, ok}}, 18);
  g_itf[CONTROL] = make("MediaControl", {q, ad, re, none, none, none, none, {"Run", 1, [](Args) -> u32 { return set_play(true); }}, {"Pause", 1, [](Args) -> u32 { return set_play(false); }}, {"Stop", 1, [](Args) -> u32 { return set_play(false); }},
    {"GetState", 3, [](Args a) -> u32 { Movie* m = movie(); wr<u32>(a(2), m && m->play ? 2 : 0); return 0; }}, {"RenderFile", 2, fail}, none, none, none, {"StopWhenReady", 1, [](Args) -> u32 { return set_play(false); }}}, 16);
  g_itf[SEEKING] = make("MediaSeeking", {q, ad, re, {"GetCapabilities", 2, [](Args a) -> u32 { wr<u32>(a(1), 0x37); return 0; }}, {"CheckCapabilities", 2, ok}, {"IsFormatSupported", 2, ok}, {"QueryPreferredFormat", 2, ok}, {"GetTimeFormat", 2, ok}, {"IsUsingTimeFormat", 2, ok}, {"SetTimeFormat", 2, ok},
    {"GetDuration", 2, [](Args a) -> u32 { Movie* m = movie(); wr<u64>(a(1), m ? (u64)std::max<i64>(m->fmt->duration, 0) * 10 : 0); return 0; }}, {"GetStopPosition", 2, fail}, {"GetCurrentPosition", 2, [](Args a) -> u32 { Movie* m = movie(); wr<u64>(a(1), m ? (u64)m->clock : 0); return 0; }}, {"ConvertTimeFormat", 7, fail},
    {"SetPositions", 5, [](Args a) -> u32 { Movie* m = movie(); if (m && a(1) && (a(2) & 3) == 1) m->rewind((i64)rd<u64>(a(1))); return 0; }}, {"GetPositions", 3, fail}, {"GetAvailable", 3, fail}, {"SetRate", 3, ok}, {"GetRate", 2, fail}, {"GetPreroll", 2, fail}}, 19);
  g_itf[EVENTS] = make("MediaEvent", {q, ad, re, none, none, none, none, {"GetEventHandle", 2, fail}, {"GetEvent", 5, [](Args a) -> u32 { Movie* m = movie(); u32 t = texture(); if (!m || !t || !m->tick(t)) return E_ABORT_; wr<u32>(a(1), 1); wr<u32>(a(2), 0); wr<u32>(a(3), 0); return 0; }},   // EC_COMPLETE
    {"WaitForCompletion", 3, fail}, {"CancelDefaultHandling", 2, ok}, {"RestoreDefaultHandling", 2, ok}, {"FreeEventParams", 4, ok}}, 13);
  g_itf[AUDIO] = make("BasicAudio", {q, ad, re, none, none, none, none, {"put_Volume", 2, [](Args a) -> u32 { if (Movie* m = movie()) m->volume = (i32)a(1) <= -10000 ? 0 : powf(10.f, (float)std::min((i32)a(1), 0) / 2000.f); return 0; }}, {"get_Volume", 2, [](Args a) -> u32 { wr<u32>(a(1), 0); return 0; }}, {"put_Balance", 2, ok}, {"get_Balance", 2, fail}}, 11);
  ComMethod qr{"QueryInterface", 3, query_reader}, ro{"AddRef", 1, one}, rr{"Release", 1, one};
  g_itf[READER] = make("MovieReader", {qr, ro, rr, none, none, none, none, none, none, none, none, {"FindPin", 3, [](Args a) -> u32 { wr<u32>(a(2), g_itf[PIN]); return 0; }}}, 15);
  g_itf[SOURCE] = make("MovieSource", {qr, ro, rr, {"Load", 3, [](Args a) -> u32 { if (!g_graph) return E_FAIL_; g_graph->path = movie_file(host_path_of(a(1))); return 0; }}, {"GetCurFile", 3, fail}}, 5);
  g_itf[PIN] = make("MoviePin", {qr, ro, rr}, 18);
}
}  // namespace

// CoCreateInstance for the two classes the player asks for. The game has one movie at a time.
u32 movie_create(u32 clsid) {
  if (clsid == 0x187463A0) { build(); return g_itf[READER]; }               // WMAsfReader
  if (clsid != 0xE436EBB3) return 0;                                      // FilterGraph
  build(); if (g_graph) { host_log("movie: a second graph"); return 0; }
  g_graph = new Graph; return g_itf[BUILDER];
}
void movie_mix(float* out, u32 frames) { std::lock_guard l(g_play); if (g_playing) g_playing->mix(out, frames); }
