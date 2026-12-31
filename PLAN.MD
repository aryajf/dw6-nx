# Rencana DW6-NX

Target: 60 fps stabil, 720p handheld dan 1080p docked, dengan pengaturan grafis khusus Switch.

## Kenapa target ini masuk akal

Dari `dw6overhaul.log` di PC ini, saat battle dengan setelan Ultra: update 2,3-3,1 ms, render 0,7-0,9 ms, 200-320 draw call per frame (puncak 571), 0,10-0,13 juta segitiga. Beban GPU-nya ringan untuk Tegra X1. Risikonya di CPU: Cortex-A57 1,02 GHz jauh lebih lambat dari Ryzen, dan kode recomp punya overhead. Hasil ukur pertama di konsol (run2, Yellow Turban Free Mode, 720p): 13,1 fps, thread game 59,9 ms per frame, menunggu layar 1,1 ms, 440 draw. Run3 (setelah register guest dipetakan ke register ARM): Yellow Turban 42-54 fps, Challenge sekitar 60 fps, menu persiapan 27-42 fps. Di pertempuran batasnya CPU; di menu batasnya GPU. Run7: Invasion of Xu Chang 44-58 fps (thread game 15-19 ms), intro kotanya 34 fps (28,4 ms, 1024 draw). Run8: menu dan stage ringan 60 fps; Hu Lao Gate HIGH + FAR 53-55 fps (thread game 14,7-15,2 ms, GPU sekitar 12 ms, 860-930 draw). Run10 (build 1231-1923, thread render dan resolusi dinamis): pertempuran rata-rata 59,6 fps, terendah 55,2, 23 dari 26 blok 300 frame di 59 fps ke atas, thread game 11,0 ms, sampai 1.293 draw.

## Tahap

| # | Tahap | Status |
|---|---|---|
| 1 | Analisis EXE: fungsi, blok, jump table | Selesai: 15.655 fungsi termasuk modul mod, 343 jump table |
| 2 | Translator x86 -> C++ | Selesai: 7 titik belum didukung (LES, FNSAVE, FRSTOR, FNSTENV, FLDENV), belum pernah terkena |
| 3 | Uji diferensial terhadap Unicorn | 0 beda. Terakhir: PC 208 + 7 native cocok, AArch64 171 + 7 cocok (sisanya dilewati: acuan fault di input acak) |
| 4 | Runtime Windows, thread, file, waktu | Jalan di PC sampai pertempuran |
| 5 | Direct3D 9 | Jalan di PC lewat backend D3D9 asli (menu, briefing, demo, Challenge Mode) |
| 6 | Backend deko3d + shader | Jalan di konsol. Tekstur rusak (Hu Lao Gate, tembok Xu Chang): tinggi tile yang dipilih deko3d tidak cocok untuk tekstur tertentu, sekarang dipilih `tile_size` di `deko_gpu.cpp`; **belum dikonfirmasi di konsol**. Perbaikan cache L2 di build 1231-1445 tidak menyembuhkannya. Anti-aliasing 4x/2x (gambar adegan multisample + resolve) dan jawaban format untuk DYNAMIC LIGHTING juga baru teruji di PC. Bagian Direct3D jalan di thread sendiri (`render_thread.cpp`): di PC thread game Hu Lao Gate 15,9 -> 5,7 ms, di konsol belum diukur. Run9: tekstur benar di konsol. Gambar ungu berasal dari shader hasil uam (dua instruksi dijalankan bersamaan padahal saling bergantung), diperbaiki `single_issue` di `shaderpack.py`; **belum dikonfirmasi di konsol** |
| 7 | Input HID lewat DirectInput | Jalan di konsol untuk satu pemain. Dua pemain: pembagian kontroler ada di `input.cpp` dan teruji di PC. Sisi Switch (`plat_nx.cpp`: Joy-Con tunggal, getar per pemain, layar kontroler sistem saat Joy-Con dilepas) **belum diuji di konsol** |
| 8 | Audio (DirectSound -> audout) | Jalan di konsol. Mixer tidak lagi memegang lock selama mencampur suara; efeknya belum diukur di konsol |
| 9 | Uji konsol | `testing_logs/run1/` sampai `run11/` (hanya lokal, tidak di git); v1.0 menunggu run12 |
| 10 | Profiling dan optimasi 60 fps di konsol | Berjalan. Run3: 8% waktu thread game habis di perebutan lock, 12% di `Sleep`. Sudah diubah: lock mixer dan handle, `Sleep(0)` adaptif, konstanta shader, pemakaian ulang thread, alpha test. Setelah run7: tujuh fungsi terpanas ditulis native (`native.h`) dan empat getter dibaca di tempat. Di profil Xu Chang, fungsi filter sampler (`408ba0` dengan `memmove` dan `60e550` yang dipanggilnya) memakan 22-27% thread game. Sisa terbesar: menunggu worker di `6870e0`, 13-30%. Setelah run8: thread render terpisah, dan kode yang sering dipakai ditaruh berdekatan (`HOT`, `hot.txt`, `tools/hotlist.py`). Target di Hu Lao Gate FAR: 18,3 -> 16,6 ms per frame, menunggu run9. Run9, Hu Lao Gate: 45-51 fps, dibatasi GPU (18-19 ms per frame; thread game 14,4-16,1 ms). Jawabannya resolusi adegan dinamis (100-70 %, antarmuka tetap 720p) dan anisotropi maksimal 4; teruji di PC, **belum diukur di konsol** |
| 11 | Mod DW6 Overhaul | Tahap 1 (file pengganti) dan tahap 2 (fitur DLL) selesai di PC: 10 perwira tamu, perwira dan pertempuran PS2, 267 kostum, kuda, senjata mythic, menu musik 156 lagu, suara. **Belum diuji di konsol.** Belum ikut: api energi pada aura (`aura_glow`) dan `draw_distance` mod |
| 12 | Movie | Jalan di konsol dengan suara (run8). Movie HD mod (720p, 60 gambar per detik) jalan di PC; di Switch memakai dekoder video perangkat keras (NVDEC lewat FFmpeg), **belum diuji di konsol**. Tanpa dekoder itu dipakai movie asli |
| 14 | Menu utama, layar loading, update | Selesai di PC (`launcher.cpp`, `updater.cpp`): menu dengan musik, Settings, unduhan dari server tiruan (berhasil, versi sama, file rusak ditolak), jawaban GitHub untuk repo private. **Belum diuji di konsol**, termasuk penggantian NRO (`plat_install`) dan TLS lewat libnx |
| 13 | Dua pemain (layar terbagi) | Jalan di PC: bergabung, memilih perwira, bertarung, kamera masing-masing. Gambar pemain 2 dulu salah karena `SetTransform` diabaikan (`in_viewport` di `gpu.h`). Biaya CPU per frame sama dengan satu pemain; belum diukur di konsol |

## Setelah run10 dan run11

Semua teruji di PC, **belum dikonfirmasi di konsol**:

- Suara menu hilang dan force close di WARHORSES (Camp dan Preparation) punya satu sebab: `liveness.py` menganggap fungsi game yang alamatnya disebut di modul mod memakai konvensi panggilan standar, sehingga argumen di register SSE hilang (volume -10000, bukan -431). Sekarang hanya pointer milik game sendiri yang dihitung; panggilan tidak langsung dari modul menyimpan semua register SSE yang ditulis pemanggil.
- Framedrop di SELECT STORY: lapisan asap selebar layar digambar 25 kali luas layar. Sekarang digambar di target setengah ukuran lalu ditempel sekali (`Haze` di `d3d9.cpp`, `light_haze`).
- OPTIONS tidak tersimpan: game hanya menyimpannya lewat SAVE/LOAD. Sekarang ada `save/options.dat` (`patches.cpp`).
- Tekstur aneh antara briefing dan movie: tekstur baru yang belum diisi menampilkan isi memori GPU lama. Sekarang diisi hitam (`upload` di `deko_gpu.cpp`).

## Mod

Fitur DLL mod ikut diterjemahkan ke kode native. 29 file sumbernya dikompilasi menjadi modul x86 kecil di alamat tetap `0xC00000` (`tools/mod/`, `runtime/mod/`), lalu dua putaran: (1) game asli + modul diterjemahkan dan bagian awal modul dijalankan sekali di PC, yang mencatat setiap perubahan kodenya (`build/mod/snapshot.txt`); (2) perubahan itu dipasang ke image EXE sebelum diterjemahkan, sehingga hook mod menjadi bagian dari fungsi game tanpa biaya tambahan. Saat game mulai, `overhaul.cpp` menjalankan awal modul lagi (tabel data) dan mencocokkan hash perubahan kodenya; kalau berbeda, folder `mods` tidak lengkap dan game berhenti dengan pesan. Fitur khusus PC (menu ImGui, HDR, SMAA, SDL) tidak ikut.

Penggantian file `mods/` (loose files, 9,6 GB, 7,9 GB di antaranya movie) ditangani langsung di lapisan file runtime.

## Profil grafis Switch (awal, disetel setelah profiling)

| Setelan | PC sekarang | Handheld 720p | Docked 1080p |
|---|---|---|---|
| shadow_scale | 4 (4096) | 1 (1024) | 2 (2048) |
| msaa / post_aa | 4 / SMAA | 0 / FXAA | 0 / FXAA |
| anisotropy | 16 | 4 | 8 |
| draw_distance | 3 | 1 | 1,5 |
| crowd_detail | 2 | 0 | 1 |
| high_refresh | 1 | 0 | 0 |

## Hal terbuka

- Shader yang baru muncul di level lain belum ada di `shaders.pak` (sejak v1.0 di dalam NRO). Konsol menyimpannya ke `shaders_missing/`; PC menyimpannya ke `shaders/`.
- Musou Mode: pertempuran pertama (Hu Lao Gate) jalan di PC, belum diuji di konsol. Rute skripnya `start@4000 a@9500 a@15000 a@20000 a@25000 a@34000 a@38000 a@44000 a@50000 start@66000 a@69000 a@80000 ...` pada `DW6_SPEED=3`.
- Sinyal event yang menyatu bisa membuat game menunggu selamanya saat loading (thread pekerja memakai satu event untuk "mulai" dan "ada kerjaan"). `SetEvent` sekarang menunggu thread baru sampai di `Wait` pertamanya.
- `check_bones` di `d3d9.cpp` mengganti matriks tulang yang rusak dan mencatatnya (`bones:` di log). Kalau senjata masih memanjang tanpa baris itu, sebabnya di sisi GPU.
- Crash Atmosphere (run5-run7) ada di `ams.mitm`: beberapa permintaan file sekaligus. Sejak satu sesi file dan pembacaan besar langsung, tidak muncul di run8.
- Kode game mengandalkan urutan memori x86 (menunggu flag dengan `Sleep(0)`). Ini dugaan kuat penyebab tombak memanjang satu frame di Challenge: flag "selesai" bisa terlihat sebelum matriks tulangnya. `emit.py` memasang barrier di 463 fungsi yang memakai impor sinkronisasi (`SYNC`). Belum cukup: gejalanya masih ada di run7. Critical section dan Interlocked sekarang juga pagar penuh.
- `6ba370` (bagian dalam atan2 runtime C) berbeda di uji diferensial; dipanggil di luar konteks, perlu dicek.
- 62 lompatan register dan 56 jump table tanpa pembatas `cmp`: dilacak lewat trap runtime bila targetnya tidak dikenal.
- D3D9 asli memaksa x87 ke presisi 24-bit; recomp memakai double. Awasi kalau ada perbedaan logika.
- Challenge Mode memang tampil tanpa bayangan seperti Free Mode; versi PC asli sama. Bukan kesalahan port.
- Hu Lao Gate gelap kalau DYNAMIC LIGHTING mati; dengan opsi itu menyala jauh lebih terang.
- Kalau dekoder perangkat keras gagal di tengah movie, movie itu tinggal suaranya; movie berikutnya kembali ke versi asli.
- Penanganan exception C++ (`RaiseException`, `RtlUnwind`) belum ada.
