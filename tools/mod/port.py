"""Copies the game features of the DW6 Overhaul mod (third_party/DW6-Overhaul, only read) to build/mod/src and adapts them to clang and to
the small library in runtime/mod/. usage: port.py <mod dir> <out dir>"""
import os, re, sys
M, O = sys.argv[1] + "/src", sys.argv[2]
GAME = """roster weapon_names voice_bank ps2content ps2maps ps2battles slot42 officer_texts slot42_content slot42_voice battle_sound battle_memory
 guest_bullets movesets weapon_kinds weapon_models ps2hits renbu_musou engine_fixes full_stats king_horses challenges music_menu mythic_weapons
 extra_outfits evolved_aura transform_clip outfit_diamonds outfit_files renbu_aura test_orochi""".split()
def out(name, text):
    p = os.path.join(O, name); os.makedirs(os.path.dirname(p), exist_ok=True)
    if not (os.path.exists(p) and open(p, encoding="utf8").read() == text): open(p, "w", encoding="utf8", newline="\n").write(text)
def port(t):
    t = t.replace("std::ifstream", "ovl::File").replace("#include <fstream>", '#include "ovl.h"').replace("#include <filesystem>", '#include "ovl.h"')
    # MSVC turns functions into void* by itself, clang does not.
    t = re.sub(r"(\bbool (?:WriteJmp|WriteCall|Retarget|RedirectCall)\([^)]*?)(?:const )?void\* (target|thunk)\)", r"\1ovl::Ptr \2)", t)
    t = re.sub(r"reinterpret_cast<uintptr_t>\((target|thunk)\)", r"uintptr_t((void*)\1)", t)
    # clang has no relocation for "push offset function": the address comes from a variable.
    t = t.replace("  __declspec(naked) void name() { \\\n    __asm { push offset handler   \\", "  static void* volatile name##P = reinterpret_cast<void*>(&handler); __declspec(naked) void name() { \\\n    __asm { push dword ptr [name##P] \\")
    t = re.sub(r"__declspec\(naked\) void (\w+)\(\) \{\n  __asm \{\n    push offset (\w+)", r"static void* volatile \1P = reinterpret_cast<void*>(&\2);\n__declspec(naked) void \1() {\n  __asm {\n    push dword ptr [\1P]", t)
    t = re.sub(r"(hooks::Detour\([^,;]+?, )(&?[A-Z]\w+)(,\s)", r"\1ovl::Ptr(\2)\3", t)
    t = t.replace("bool PatchCall(uintptr_t at, const void* to)", "bool PatchCall(uintptr_t at, ovl::Ptr to)").replace("static_cast<uint32_t>(reinterpret_cast<uintptr_t>(to) - (at + 5))", "uint32_t(uintptr_t(to) - (at + 5))").replace("(At<const uint8_t* const*>(actor, 0)[", "(At<uint8_t* const*>(actor, 0)[")
    t = t.replace("std::call_once", "ovl::call_once").replace("std::once_flag", "ovl::once_flag")
    # Code made at the start lies in the module, where the translator finds it.
    t = re.sub(r"g_stubs = static_cast<uint8_t\*>\(\s*VirtualAlloc\([^;]*;", "g_stubs = ovl_stubs; static_assert(kSiteCount * kStubSize <= 16384);", t)
    if "ovl_stubs" in t: t = t.replace("namespace dw6::game {", 'extern "C" uint8_t ovl_stubs[];\nnamespace dw6::game {', 1)
    return t
for d in ("core", "game", "gfx", "input", "video"):
    for f in os.listdir(f"{M}/{d}"):
        if f.endswith((".h", ".inc")): out(f"{d}/{f}", port(open(f"{M}/{d}/{f}", encoding="utf8").read()))
def diamonds(t):   # the pictures of the outfit row are painted with GDI+: done once on the PC (diamonds.cpp -> mods/ui/outfit_diamonds.g1t), read here
    a, b = t.index("void Paint("), t.index("// FUN_006259A0"); code = t[a:b]
    out("../diamonds.cpp", "#include <windows.h>\n#include <objidl.h>\n#include <algorithm>\nnamespace Gdiplus { using std::min; using std::max; }\n#include <gdiplus.h>\n#include <cstdint>\n#include <cstdio>\n#include <cstring>\n#include <vector>\nconstexpr int kCell = 128, kMips = 4, kGrid = 4, kMaxOutfits = 9;\n" + code +
        'int main(int, char** v) { auto f = MakeFile(); FILE* o = fopen(v[1], "wb"); fwrite(f.data(), 1, f.size(), o); fclose(o); printf("%zu bytes\\n", f.size()); return f.empty(); }\n')
    return t[:a] + 'std::vector<uint8_t> MakeFile() {\n  std::vector<uint8_t> v; ovl::File f(L"C:\\\\DW6\\\\mods\\\\ui\\\\outfit_diamonds.g1t", std::ios::binary | std::ios::ate); if (!f) return v;\n  v.resize(f.tellg()); f.seekg(0); f.read(reinterpret_cast<char*>(v.data()), v.size()); return v;\n}\n\n' + t[b:].replace("#include <gdiplus.h>", "")
def swap(t, *pairs):       # every text has to be there once: a new version of the mod must not slip through
    for a, b in pairs:
        if t.count(a) != 1: raise SystemExit("port.py: %d times in the source: %s" % (t.count(a), a[:70]))
        t = t.replace(a, b)
    return t
def cut(t, a, b): i = t.index(a); return t[:i] + t[t.index(b, i):]
# Which weapon sets are on is chosen at every start, but the changes to the game's code are fixed when it is translated. So all of them
# are made always; without a set they behave like the stock code. (weapon_kinds.cpp kFan: LIVE in emit.py reads that number at run time.)
def movesets(t): return swap(t, ("  ReadChoice();\n  if (!AnyMoveset()) return;\n", "  ReadChoice();\n  InstallWeaponModels();\n"), ("#include \"game/weapon_models.h\"\n", "#include \"game/weapon_models.h\"\nnamespace dw6::game { bool InstallWeaponModels(); }\n"))
def weapon_models(t): return swap(t, ("int FreeWeaponModels() {", "bool InstallWeaponModels() { return Install(); }\nint FreeWeaponModels() {"))
def weapon_kinds(t): return swap(t, ("bool ends = false, wide = false, joints = false;", "bool ends = true, wide = true, joints = true;"))
def test_orochi(t):        # only the part for the added officers and the weapon sets, not the test on Lu Bu
    t = cut(t, "// Does the test folder take", "}  // namespace\n\nvoid InstallTestOrochi"); t = cut(t, "  std::error_code ec;", "  bool guest = false;")
    return swap(t, ("if (!g_lu_bu && !guest && !AnyMoveset()) return;", ""), ("  if (g_lu_bu) InstallOnePieceWeapon();\n", ""))
def aura_glow(t):          # the hooks go in at the start; the outline is drawn in 1024 x 1024
    t = swap(t, ("void Install(IDirect3DDevice9* dev) {", "}\nvoid Install() {"), ("  g_tid = GetCurrentThreadId();\n  g_dev = dev;\n", ""), ("  LOG(\"aura_glow: energy flames ready\");\n}\n\n}  // namespace", "  LOG(\"aura_glow: energy flames ready\");\n}\n"),
             ("  if (want) Install(dev);\n", "  g_dev = dev; g_tid = GetCurrentThreadId();\n")); return t
for n in GAME: t = port(open(f"{M}/game/{n}.cpp", encoding="utf8").read()); out(f"game/{n}.cpp", {"outfit_diamonds": diamonds, "movesets": movesets, "weapon_models": weapon_models, "weapon_kinds": weapon_kinds, "test_orochi": test_orochi}.get(n, lambda t: t)(t))
out("game/aura_glow.cpp", aura_glow(port(open(f"{M}/gfx/aura_glow.cpp", encoding="utf8").read())))
def core(t): return swap(t, ("constexpr UINT kMaskSize = 2048,", "constexpr UINT kMaskSize = 1024,"),   # no copy through system memory: the runtime's textures can all be written
    ("    if (SUCCEEDED(hr))\n      hr = dev->CreateTexture(kNoiseSize, kNoiseSize, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &noise_, nullptr);\n", "    if (SUCCEEDED(hr)) noise_ = from, from = nullptr;\n"), ("SUCCEEDED(hr = from->LockRect(", "SUCCEEDED(hr = noise_->LockRect("), ("      from->UnlockRect(0);\n      hr = dev->UpdateTexture(from, noise_);\n", "      noise_->UnlockRect(0);\n"))
out("gfx/aura_glow_core.h", core(port(open(f"{M}/gfx/aura_glow_core.h", encoding="utf8").read())))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); import hlsl; hlsl.build(f"{M}/gfx/shaders/aura_glow.hlsl", out)
print(" ".join(GAME + ["aura_glow"]))
