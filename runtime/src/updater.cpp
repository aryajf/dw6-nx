// Looks for a newer release of this program on GitHub and downloads its NRO. A private repository only answers with a token:
// the player puts one that may read that repository into github_token.txt next to the game. It is never part of the program.
#include <curl/curl.h>
#include <mutex>
#include "launcher.h"
extern "C" {
#include <libavutil/mem.h>
#include <libavutil/sha.h>
}
#ifdef __SWITCH__
#include <switch.h>
#endif

namespace {
constexpr const char* kRepo = "aryajf/dw6-nx"; constexpr const char* kFile = "dw6-nx.nro";
std::mutex g_m; Update g_now; std::string g_url, g_digest; bool g_busy = false;
void set(Update::State s, const std::string& text) { std::lock_guard l(g_m); g_now.state = s; g_now.text = text; if (s == Update::Failed) host_log("update: %s", text.c_str()); }
std::string token() {
  std::string t; if (FILE* f = fopen((plat_write_root() + "github_token.txt").c_str(), "r")) { char b[256]; if (fgets(b, sizeof b, f)) t = b; fclose(f); }
  while (!t.empty() && (u8)t.back() <= 32) t.pop_back();
  while (!t.empty() && (u8)t[0] <= 32) t.erase(0, 1);
  for (char c : t) if ((u8)c <= 32 || (u8)c > 126) return "";   // it goes into a header line
  return t;
}
bool network() {
  static bool on = [] {
#ifdef __SWITCH__
    if (R_FAILED(socketInitializeDefault())) return false;
#endif
    return curl_global_init(CURL_GLOBAL_DEFAULT) == 0; }();
  return on;
}
// The status of the answer, or -1 with the reason in `why`.
long get(const std::string& url, const char* accept, size_t (*take)(char*, size_t, size_t, void*), void* to, std::string* why) {
  CURL* c = network() ? curl_easy_init() : nullptr; if (!c) { *why = "The network is not available."; return -1; }
  curl_slist* h = curl_slist_append(nullptr, (std::string("Accept: ") + accept).c_str()); h = curl_slist_append(h, "X-GitHub-Api-Version: 2022-11-28");
  if (std::string t = token(); !t.empty()) h = curl_slist_append(h, ("Authorization: Bearer " + t).c_str());   // curl does not pass it on to another host
  curl_easy_setopt(c, CURLOPT_URL, url.c_str()); curl_easy_setopt(c, CURLOPT_HTTPHEADER, h); curl_easy_setopt(c, CURLOPT_USERAGENT, "homebrew-updater"); curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L); curl_easy_setopt(c, CURLOPT_MAXREDIRS, 5L); curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L); curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1000L); curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 30L); curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, take); curl_easy_setopt(c, CURLOPT_WRITEDATA, to); curl_easy_setopt(c, CURLOPT_BUFFERSIZE, 262144L);
#ifdef __SWITCH__
  curl_easy_setopt(c, CURLOPT_PROTOCOLS, (long)CURLPROTO_HTTPS); curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS, (long)CURLPROTO_HTTPS);
#else
  if (const char* ca = getenv("DW6_CA")) curl_easy_setopt(c, CURLOPT_CAINFO, ca);
#endif
  CURLcode e = curl_easy_perform(c); long code = -1; if (e == CURLE_OK) curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code); else { *why = std::string("No connection to GitHub:\n") + curl_easy_strerror(e); host_log("update: curl error %d", (int)e); }
  curl_slist_free_all(h); curl_easy_cleanup(c); return code;
}
// The value behind "key": from `at` on, as text; strings without their quotes.
std::string value(const std::string& j, const char* key, size_t at, size_t* where = nullptr) {
  std::string k = std::string("\"") + key + "\""; size_t p = j.find(k, at); if (p == std::string::npos) return "";
  if (where) *where = p;
  p = j.find_first_not_of(" \t\r\n:", p + k.size()); if (p == std::string::npos) return "";
  return j[p] == '"' ? j.substr(p + 1, j.find('"', p + 1) - p - 1) : j.substr(p, j.find_first_of(",}] \r\n", p) - p);
}
bool newer(const std::string& a, const std::string& b) {   // 1.10 > 1.9 > 1.0 = v1.0.0
  const char *x = a.c_str(), *y = b.c_str(); if (*x == 'v') ++x; if (*y == 'v') ++y;
  for (int i = 0; i < 4; ++i) { long p = strtol(x, (char**)&x, 10), q = strtol(y, (char**)&y, 10); if (p != q) return p > q; if (*x == '.') ++x; if (*y == '.') ++y; }
  return false;
}
std::string file_sha256(const std::string& path) {
  FILE* f = path.empty() ? nullptr : fopen(path.c_str(), "rb"); if (!f) return "";
  AVSHA* s = av_sha_alloc(); av_sha_init(s, 256); std::vector<u8> b(1 << 18); for (size_t n; (n = fread(b.data(), 1, b.size(), f));) av_sha_update(s, b.data(), n);
  u8 h[32]; char hex[65]; av_sha_final(s, h); av_free(s); fclose(f); for (int i = 0; i < 32; ++i) snprintf(hex + 2 * i, 3, "%02x", h[i]);
  return hex;
}
void check(void*) {
  std::string j, why; const char* api = "https://api.github.com";
#ifndef __SWITCH__
  if (const char* e = getenv("DW6_UPDATE_API")) api = e;
#endif
  long s = get(std::string(api) + "/repos/" + kRepo + "/releases/latest", "application/vnd.github+json", [](char* p, size_t n, size_t k, void* o) { auto* t = (std::string*)o; if (t->size() > (4u << 20)) return (size_t)0; t->append(p, n * k); return n * k; }, &j, &why);
  if (s == 200) {
    std::string tag = value(j, "tag_name", 0); if (!tag.empty() && tag[0] == 'v') tag.erase(0, 1);
    size_t p = 0, at = 0; for (std::string n; (n = value(j, "name", p, &at)) != kFile && !n.empty();) p = at + 6;
    bool found = value(j, "name", p) == kFile; size_t u = found ? j.rfind("/releases/assets/", at) : std::string::npos;
    // The file of a release can be replaced without a new version: then its checksum is not the one of the running program.
    std::string sum = found ? value(j, "digest", at) : "", own = sum.compare(0, 7, "sha256:") == 0 && !newer(tag, DW6_VERSION) && !newer(DW6_VERSION, tag) ? file_sha256(plat_self()) : "";
    bool rebuilt = !own.empty() && sum.substr(7) != own;
    if (tag.empty() || u == std::string::npos) set(Update::Failed, "The newest release has no " + std::string(kFile) + ".");
    else {
      size_t q = j.rfind('"', u); std::lock_guard l(g_m); g_url = j.substr(q + 1, j.find('"', u) - q - 1); g_digest = value(j, "digest", at); g_now.tag = tag; g_now.total = strtoull(value(j, "size", at).c_str(), nullptr, 10); g_now.done = 0; g_now.text.clear();
      g_now.rebuilt = rebuilt; g_now.state = rebuilt || newer(tag, DW6_VERSION) ? Update::Newer : Update::Latest; host_log("update: newest release %s, %llu bytes, installed %s%s", tag.c_str(), (unsigned long long)g_now.total, DW6_VERSION, rebuilt ? " (another build)" : "");
    }
  } else if (s < 0) set(Update::Failed, why);
  else if (s == 401 || s == 404) set(Update::Failed, token().empty() ? "No release can be seen. The GitHub repository is private:\nmake a token that may only read it, and put it into\nswitch/dw6-nx/github_token.txt on the SD card." : "GitHub does not accept the token in github_token.txt\nfor this repository, or there is no release yet.");
  else set(Update::Failed, "GitHub answered with error " + std::to_string(s) + ".\nPlease try again later.");
  std::lock_guard l(g_m); g_busy = false;
}
struct Sink { FILE* f; AVSHA* sha; u64 n; };
void load(void*) {
  std::string url, digest, why, path = plat_write_root() + kFile + ".new"; u64 total; { std::lock_guard l(g_m); url = g_url; digest = g_digest; total = g_now.total; }
  Sink k{fopen(path.c_str(), "wb"), av_sha_alloc(), 0}; av_sha_init(k.sha, 256); long s = -1; if (!k.f) why = "The SD card cannot be written.";
  else s = get(url, "application/octet-stream", [](char* p, size_t n, size_t m, void* o) { auto* q = (Sink*)o; n *= m; av_sha_update(q->sha, (const u8*)p, n); q->n += n; { std::lock_guard l(g_m); g_now.done = q->n; } return fwrite(p, 1, n, q->f); }, &k, &why);
  bool written = k.f && !fclose(k.f); u8 h[32]; char hex[65]; av_sha_final(k.sha, h); av_free(k.sha); for (int i = 0; i < 32; ++i) snprintf(hex + 2 * i, 3, "%02x", h[i]);
  char mark[4] = {}; if (FILE* f = fopen(path.c_str(), "rb")) { fseek(f, 16, SEEK_SET); (void)!fread(mark, 1, 4, f); fclose(f); }
  if (s >= 0 && s != 200) why = "GitHub answered with error " + std::to_string(s) + ".";
  else if (s == 200 && (!written || k.n != total || memcmp(mark, "NRO0", 4) || (digest.compare(0, 7, "sha256:") == 0 && digest.substr(7) != hex))) why = "The download is damaged. Please try again.";
  if (why.empty()) { host_log("update: %llu bytes loaded, sha256 %s", (unsigned long long)k.n, hex); set(Update::Ready, path); } else { remove(path.c_str()); set(Update::Failed, why); }
  std::lock_guard l(g_m); g_busy = false;
}
void start(Update::State s, void (*fn)(void*)) { { std::lock_guard l(g_m); if (g_busy) return; g_busy = true; g_now.state = s; g_now.text.clear(); } if (!plat_thread(fn, nullptr)) { set(Update::Failed, "Out of memory."); std::lock_guard l(g_m); g_busy = false; } }
}  // namespace

Update update_now() { std::lock_guard l(g_m); return g_now; }
void update_check() { start(Update::Checking, check); }
void update_load() { start(Update::Loading, load); }
