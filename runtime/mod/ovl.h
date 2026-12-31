// Stand-ins for what the mod's features use of the MSVC library and Windows (tools/mod/port.py puts them in place).
#pragma once
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <ios>
#include <string>
#define __try if (true)
#define __except(x) else
namespace ovl {
extern "C" {
__declspec(dllimport) uint32_t __stdcall ModOpen(const wchar_t* path);      // 0: not there
__declspec(dllimport) uint32_t __stdcall ModRead(uint32_t f, uint32_t at, void* to, uint32_t n);
__declspec(dllimport) uint32_t __stdcall ModSize(uint32_t f);
__declspec(dllimport) void __stdcall ModClose(uint32_t f);
}
struct Ptr { void* p; Ptr(const void* q) : p(const_cast<void*>(q)) {} template <class R, class... A> Ptr(R (*f)(A...)) : p(reinterpret_cast<void*>(f)) {} template <class R, class... A> Ptr(R(__stdcall* f)(A...)) : p(reinterpret_cast<void*>(f)) {} template <class R, class... A> Ptr(R(__fastcall* f)(A...)) : p(reinterpret_cast<void*>(f)) {} template <class R, class... A> Ptr(R(__thiscall* f)(A...)) : p(reinterpret_cast<void*>(f)) {}
  operator void*() const { return p; } explicit operator uintptr_t() const { return reinterpret_cast<uintptr_t>(p); } };
class File {                                // the part of std::ifstream the mod uses
  uint32_t f_, size_ = 0, at_ = 0, got_ = 0; bool bad_ = false;
 public:
  struct traits_type { static int eof() { return -1; } };
  File(const std::wstring& path, std::ios::openmode m = std::ios::binary) : f_(ModOpen(path.c_str())) { if (f_) size_ = ModSize(f_); bad_ = !f_; if (m & std::ios::ate) at_ = size_; }
  File(const File&) = delete;
  ~File() { if (f_) ModClose(f_); }
  explicit operator bool() const { return !bad_; }
  bool operator!() const { return bad_; }
  bool is_open() const { return f_ != 0; }
  bool good() const { return !bad_; }
  uint32_t tellg() const { return bad_ ? ~0u : at_; }
  File& seekg(uint32_t at, std::ios::seekdir d = std::ios::beg) { if (f_) at_ = d == std::ios::end ? size_ + at : d == std::ios::cur ? at_ + at : at; return *this; }
  File& read(char* to, uint32_t n) { got_ = bad_ ? 0 : ModRead(f_, at_, to, n); at_ += got_; if (got_ != n) bad_ = true; return *this; }
  void clear() { bad_ = !f_; }
  uint32_t gcount() const { return got_; }
  int peek() { unsigned char c; if (bad_ || !ModRead(f_, at_, &c, 1)) return -1; return c; }
  bool eof() const { return at_ >= size_; }
  int get() { char c; read(&c, 1); return got_ ? (unsigned char)c : -1; }
};
inline File& getline(File& f, std::string& s) { s.clear(); int c, n = 0; while ((c = f.get()) >= 0) { ++n; if (c == '\n') break; s += (char)c; } if (n && c < 0) f.clear(); return f; }
}  // namespace ovl
namespace std { using ovl::getline; }
namespace ovl { struct once_flag { bool done = false; }; template <class F> void call_once(once_flag& o, F f) { if (!o.done) { o.done = true; f(); } } }
