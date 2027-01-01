# DW6-NX

Recompile statis DW6_WIN.exe (x86, D3D9) ke Switch homebrew (AArch64, deko3d). Bahasa komunikasi dengan user: Indonesia. Status dan tahap: PLAN.MD. Perintah build: README.MD.

## Struktur

- `tools/recomp/analyze.py` cari fungsi, `emit.py` x86 -> C++, `difftest.py` uji lawan Unicorn, `shaders.py` / `sm2glsl.py` / `shaderpack.py` shader, `guestdis.py` disassembler (`tools/gd.sh <alamat>`).
- `runtime/include/guest.h` state CPU dan helper instruksi, `guest_code.h` makro untuk kode hasil generate; mengubahnya memicu build ulang ~5 menit.
- Di AArch64 (`GUEST_PINNED`) register guest tinggal di w19-w26, `g_mem` di x27, `Cpu*` di x28; lintasan host/guest hanya lewat `runtime/src/bridge_a64.cpp`. Di PC register ada di `struct Cpu`. `tools/recomp/liveness.py` menentukan register SSE mana yang perlu disalin di setiap panggilan.
- `PATCHES` di `analyze.py` hanya dipakai tanpa modul mod (`DW6_NOMODULE=1`); dengan modul, perubahan byte EXE datang dari `build/mod/snapshot.txt`. `HOT` / `tools/recomp/hot.txt` menaruh kode yang sering dipakai berdekatan; dibuat dengan `tools/hotlist.py`.
- `runtime/include/native.h` versi tulisan tangan dari fungsi terpanas; daftarnya `NATIVE` / `GETTERS` di `emit.py`. Uji dengan `tools/difftest.sh native 1 150` (juga `a64`). `NRET` meniru `ret` dan mengisi `c->eip` untuk pemeriksaan di PC.
- `runtime/mod/` + `tools/mod/`: fitur DLL mod sebagai modul x86 di `0xC00000`, diterjemahkan bersama game (`tools/mod/regen.sh`, dua putaran, lihat PLAN.MD). `tools/mod/check.py` mencari hook yang membuang atau mengubah alamat kembalinya: daftarkan di `SKIPS` / `ALT_RET` di `analyze.py`. Hook yang mengembalikan flag ditemukan sendiri (`Emitter.flags`, lewat `Cpu.fl`).
- `runtime/src/`: `overhaul` (menjalankan modul mod dan fungsi host-nya), `core` (memori, loader, dispatch, thread), `win32` (API Windows), `d3d9`, `dsound`, `movie` (WMV lewat FFmpeg, meniru DirectShow), `mods` (file pengganti dari `mods/`), `render_thread` (meneruskan draw ke backend di thread lain; backend hanya melihat salinan "twin" dari `D3dRes`), `input` (dua pad, pembagian kontroler ke pemain), `patches` (hook ke fungsi game, daftar `HOOKS` di `emit.py`, dan `dw6-nx.ini`), `overlay` (baris FPS, menu + dan -), `launcher` (menu utama, Settings, layar loading; digambar CPU ke satu gambar 1280x720), `updater` (rilis GitHub lewat libcurl), `buttons` (ikon tombol Switch, PlayStation, atau Xbox dicat ke tekstur antarmuka `station_e[26]`), `detail` (jarak pandang, detail prajurit, kabut, kamera, bayangan), `options` (daftar opsi yang dipakai bersama oleh Settings dan menu + dan -), `lang` (teks empat bahasa dan huruf), `post.h` (FXAA, SMAA, penajam movie), `*_gpu` (backend: `deko_gpu` Switch, `d3d9_gpu` PC), `plat_win` / `plat_nx`.
- `build/` semuanya hasil generate. `third_party/DW6-Overhaul` source mod, hanya dibaca. `GAME/` milik user, jangan diubah.

- `assets/` gambar dan musik asli dari user; `assets/launcher/` dibuat `tools/launcher_assets.py`. `VERSION` dipakai NRO dan Update Game.

## Aturan

- Jangan edit `build/gen/`; perbaiki `emit.py` lalu generate ulang.
- Alamat guest adalah offset 32-bit ke `g_mem`. Pakai `rd<T>` / `wr<T>`, jangan simpan pointer host di memori guest.
- Kode game memakai LTCG: konvensi register bisa tidak standar. Semua register dianggap hidup di setiap panggilan.
- Fungsi yang memakai impor sinkronisasi (`SYNC` di `emit.py`) mendapat barrier memori `ACQUIRE` / `RELEASE`, karena game mengandalkan urutan memori x86.
- `ExitThread` melompat keluar dengan `setjmp` / `longjmp` standar. Jangan pakai `__builtin_setjmp` di runtime: di PC variabel lokal sesudahnya salah.
- Fungsi host didaftarkan dengan `API(nama, jumlah_argumen_stack)`; jumlah yang salah merusak ESP.
- Setelah mengubah `emit.py` atau `guest.h`, jalankan `tools/difftest.sh` (juga dengan `a64`) sebelum build penuh.
- Uji di PC dulu: `bash tools/build_host.sh 6`, lalu `tools/play.sh` (sesi berskrip dengan gambar, beberapa bisa paralel) atau `tools/cycle.sh`. Profil: `DW6_PROF=<detik>` + `tools/prof.py`.
- GPU Switch tidak koheren dengan CPU: data yang ditulis CPU ke memori GPU baru aman dibaca setelah `DkInvalidateFlags_L2Cache` dengan `DkBarrier_Full`.
- Gambar dengan beberapa sampel (`ms_clear`, `ms_whole`, `ms_back` di `gpu.h`): warna dan kedalaman harus sama jumlah sampelnya, kalau tidak pass itu berjalan tanpa uji kedalaman. Nama dan bar nyawa digambar setelah gambar akhir cahaya, dan cermin air memakai buffer kedalaman adegan. Uji dengan `antialiasing=0 dynamic_lighting=0` (0 berarti menyala).
- `uam` membuka setiap putaran sampai batasnya: batasi jumlah putaran di HLSL (`tools/post_shaders.py`).
- `uam` salah menjadwalkan instruksi: penantian yang datang satu siklus setelah pembagian atau akar tidak berlaku, dan hasilnya kadang dibaca terlalu cepat, per blok 4x8 piksel. PC tidak menunjukkannya. `schedule()` di `shaderpack.py` memperbaikinya saat shader dikemas; setiap `.dksh` harus lewat sana.
- `runtime/src/cull.h` membuang bagian draw di luar layar; kotaknya meniru hitungan posisi di vertex shader. Setelah mengubahnya, uji dengan `DW6_CULLCHECK=1`: log harus bilang `0 wrong`.
- Setelah mengubah `sm2glsl.py`, bangun ulang `build/shaders`, `build/shaders_run`, dan `shaders.pak`.
- NRO untuk konsol: `DEKO=deko3d bash tools/build_nro.sh deko`. Tanpa argumen hasilnya memakai backend kosong.
- `liveness.py`: alamat fungsi game yang hanya disebut di modul mod tidak boleh membuat fungsi itu dianggap berkonvensi standar; argumen SSE-nya hilang diam-diam (suara bisu, crash warhorse).
- Sampai `CreateDevice`, backend GPU milik launcher (`screen_*` di `d3d9.cpp`); `launcher_handoff()` menghentikan thread layar loading sebelum game memakainya.
- Token GitHub hanya di kartu SD user (`github_token.txt`); jangan pernah masuk NRO, repo, atau log.
- Perubahan kode oleh modul mod tidak boleh bergantung pada setelan (hash-nya dicocokkan saat mulai). Setelan dibaca saat jalan: `config::Live()` lewat `OvlSettings`; angka di dalam kode game yang boleh berubah saat jalan ada di `LIVE`, `LIVE_32`, `LIVE_AT`, `LIVE_JMP` di `emit.py`; kode host menulisnya dengan `wr<>`. Angka lain di kode game sudah tertanam di hasil terjemahan.
- `tools/mod/hlsl.py` mengompilasi shader api energi dan menaruhnya di `build/shaders_seen`; sesudahnya bangun ulang `build/shaders_run` dan `shaders.pak`.
- Teks menu port ditulis Inggris dan lewat `tr()`; teks baru perlu entri di `lang.cpp`, lalu `tools/lang_fonts.py`. `tools/post_shaders.py` setelah mengubah `runtime/shaders/post.hlsl`.
- Opsi baru: bawaan sama dengan game asli, satu baris di `options.cpp` dengan keterangan, dan `when` yang benar (`kStart` menu utama saja, `kLive`, `kBattle` pertempuran berikutnya).
- Yang tidak aman diubah di tengah permainan (set senjata, buka perwira) hanya ada di Settings menu utama, tidak di menu + dan -.
- `esp` di kode hasil generate adalah lokal 64-bit: jumlah alamat yang memakainya harus dibungkus ke `u32`.
- Profil konsol: `tools/prof.py testing_logs/runN/prof/NN.txt` (butuh ELF di `build/a64/elf/`).
- Alat Python: `toolchain/venv/Scripts/python.exe`. Tidak ada compiler di PATH sistem.
- Uji di konsol dilakukan user; hasilnya di `testing_logs/runN/`. Jangan klaim jalan di Switch tanpa log dari sana.
- `build/gen` dan NRO turunan dari EXE game: jangan dipublikasikan. Pengecualian dari user: NRO sebagai rilis di repo private-nya, lewat `tools/release.sh`.
