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
| 11 | Mod DW6 Overhaul | Tahap 1 (file pengganti) dan tahap 2 (fitur DLL) selesai di PC: 10 perwira tamu, perwira dan pertempuran PS2, 267 kostum, kuda, senjata mythic, menu musik 156 lagu, suara. **Belum diuji di konsol.** Ikon tombol Switch di menu (`buttons.cpp`, pengganti `prompt_glyphs` mod) selesai di PC. Belum ikut: lihat "Fitur mod yang belum ada" |
| 12 | Movie | Jalan di konsol dengan suara (run8). Movie HD mod (720p, 60 gambar per detik) jalan di PC; di Switch memakai dekoder video perangkat keras (NVDEC lewat FFmpeg), **belum diuji di konsol**. Tanpa dekoder itu dipakai movie asli |
| 14 | Menu utama, layar loading, update | Menu dan ikon tombol tampil di konsol (run13). Selesai di PC: Settings empat halaman, unduhan dari server tiruan (berhasil, versi sama, file rusak ditolak), jawaban GitHub untuk repo private. **Belum diuji di konsol**: penggantian NRO (`plat_install`) dan TLS lewat libnx |
| 13 | Dua pemain (layar terbagi) | Jalan di PC: bergabung, memilih perwira, bertarung, kamera masing-masing. Gambar pemain 2 dulu salah karena `SetTransform` diabaikan (`in_viewport` di `gpu.h`). Biaya CPU per frame sama dengan satu pemain; belum diukur di konsol |

## Setelah run10 dan run11

Semua teruji di PC, **belum dikonfirmasi di konsol**:

- Suara menu hilang dan force close di WARHORSES (Camp dan Preparation) punya satu sebab: `liveness.py` menganggap fungsi game yang alamatnya disebut di modul mod memakai konvensi panggilan standar, sehingga argumen di register SSE hilang (volume -10000, bukan -431). Sekarang hanya pointer milik game sendiri yang dihitung; panggilan tidak langsung dari modul menyimpan semua register SSE yang ditulis pemanggil.
- Framedrop di SELECT STORY: lapisan asap selebar layar digambar 25 kali luas layar. Sekarang digambar di target setengah ukuran lalu ditempel sekali (`Haze` di `d3d9.cpp`, `light_haze`).
- OPTIONS tidak tersimpan: game hanya menyimpannya lewat SAVE/LOAD. Sekarang ada `save/options.dat` (`patches.cpp`).
- Tekstur aneh antara briefing dan movie: tekstur baru yang belum diisi menampilkan isi memori GPU lama. Sekarang diisi hitam (`upload` di `deko_gpu.cpp`).

## Setelah run12 dan run13

Teruji di PC, **belum dikonfirmasi di konsol**:

- Layar pemain 2 hitam: kotak yang menempelkan separuh bawah memakai deklarasi POSITION, sedangkan shader bawaan `deko_gpu.cpp` hanya membaca POSITIONT, sehingga keempat sudutnya jatuh di titik nol. `attributes()` sekarang menerima keduanya.
- Musik menu utama bisu: keluaran audio baru dibuka saat game memanggil DirectSound. Sekarang dibuka sebelum musik mulai.
- DYNAMIC LIGHTING terkunci: game mematikan opsi itu selama ANTI-ALIASING menyala. Tujuh lompatan di menu diganti (`InstallFreeLighting` di `runtime/mod/support.cpp`). Biaya GPU-nya di konsol belum diukur.
- Hu Lao Gate turun ke 53 fps (run13, semua setelan tertinggi, CHARACTERS MANY): dibatasi CPU, bukan GPU. Thread game 15,2 ms ditambah 3,4 ms menunggu pekerja animasi. Penulis kotak antarmuka (`627500`, `6272a0`, `5662a0`, sekitar 2 ms) dan pembuka kompresi (`520e80`) sekarang ditulis tangan di `native.h`; dua loop efek tidak lagi memakai barrier (`NOSYNC`).
- Fitur mod: Aura Renbu, api energi, berubah wujud, 16 set senjata, dan cheats, lewat Settings dan menu + dan -. Serangan segitiga Orochi (`test_orochi`) ikut terpasang.
- Opsi gambar dari mod, ditulis ulang di host (`detail.cpp`, `post.h`): FXAA/SMAA, penajam movie, sudut kamera, jarak pandang, detail prajurit, jarak kabut, bayangan tajam dan stabil. Semua mati di bawaan. Diuji satu per satu di Hu Lao Gate, diubah di tengah pertempuran, dan semuanya sekaligus dengan dua pemain: tanpa crash. Jarak pandang terjauh bersama kabut 3x dan detail prajurit menaikkan draw call dari sekitar 490 ke 1000 per frame. Cadangan tempat perwira dari `crowd_detail` tidak diambil.
- Challenges bisa dinyalakan (mythic dan kuda raja terpasang); menyelesaikan satu tantangan sampai hadiahnya keluar belum diuji.
- Menu dalam empat bahasa (`lang.cpp`). Teks game sendiri tetap Inggris.

## Setelah run21 dan run22

Handheld, Xia Pi dan Yellow Turban dengan kerumunan: 46-58 fps, GPU 17-22 ms pada adegan 70%. 46 frame yang diukur per pass: waktu adegan = 4,5 ms + 2,0 ms per 100 ribu indeks; jumlah draw tidak berpengaruh. Semua perubahan di bawah baru diuji di PC.

- `runtime/src/cull.h` (thread render): setiap draw dari 14 vertex shader yang dikenal dipotong per 48 segitiga dengan kotaknya sendiri (tulang untuk prajurit); yang di luar layar tidak digambar. 25-31% indeks terbuang. `DW6_CULLCHECK=1` di PC menggambar yang dibuang dan menghitung titiknya: harus 0. Saklar: `skip_unseen` di `dw6-nx.ini`. Vertex shader baru: tambahkan ke `kShaders`. Buffer yang berubah setelah dipakai tidak dipotong.
- Penajam pindah dari layar penuh (MixPS, 2,8 ms; kesalahan saya di rilis lalu, sebelumnya 0,9) ke pass cahaya terakhir pada ukuran adegan (`CrispGlowPS`).
- SMAA: tetangga dihitung di pixel shader, dan bobot hanya dihitung kalau ada tepi.
- Uji bayangan: empat bacaan menjadi dua `textureGather` (`gather()` di `sm2glsl.py`).
- Matriks tulang: pandangan kedua atas buffer yang sama (`rows()`), 37 instruksi lebih sedikit per simpul prajurit.
- **Belum selesai:** dua garis bayangan panjang yang muncul saat karakter berjalan (Xia Pi, Cao Pi berkuda). Bukan pohon menurut user; percobaan di pohon dibatalkan.

## Setelah run19 dan run20

Bintik dan kabut putih di pencahayaan dinamis hilang di konsol (run19). Yang dikerjakan sesudahnya, baru teruji di PC:

- **Bar nyawa dan nama tembus gerbang** (Hu Lao Gate, Yellow Turban; `ANTI-ALIASING` dan `DYNAMIC LIGHTING` menyala). Gambar akhir cahaya turun ke satu sampel sedangkan kedalamannya tetap empat, jadi bar sesudahnya digambar tanpa uji kedalaman. Terulang di PC dengan `antialiasing=0 dynamic_lighting=0`, hilang dengan aturan baru di `ms_whole`.
- **Cermin air** memakai buffer kedalaman adegan; dengan empat sampel ia juga tanpa uji kedalaman (`ms_back`). Bintik di air belum pernah terlihat di PC dan belum ada gambarnya dari konsol, jadi hubungannya masih dugaan.
- **Resolusi 70% di handheld**: GPU 16-19 ms per gambar dengan semua setelan tertinggi. `edge_smoothing` sekarang menggantikan MSAA, pencarian SMAA tidak lagi dibuka 255 kali oleh `uam` (400 KB menjadi 8 KB), skala berubah per 5%, gambar yang diperbesar dipertajam (RCAS), dan detail prajurit baru dikurangi kalau resolusi sudah 80% atau kurang.
- **Bayangan**: game hanya memberi bayangan pada yang terlihat kamera, jadi bayangan pohon dan bendera di luar layar muncul tiba-tiba. `hook_4948f0` dan `hook_4e9c10` menghitung jatuhnya bayangan; `hook_508970` mempertahankan pembuat bayangan dari gambar sebelumnya.
- **Sarung tangan besi Meng Huo** disiapkan di daftar Weapons tetapi disembunyikan (permintaan user) selama `mods/movesets/menghuo/gauntlets` tidak ada. Penginstal mod membuatnya dari Dynasty Warriors 8 (`set_menghuo_gauntlets`), yang tidak ada di PC ini. Pembuat mod menandainya percobaan.

## Setelah run17 dan run18

Lulus uji di PC; hasilnya di konsol menunggu log run berikutnya.

- **Bintik dan "awan putih" pada DYNAMIC LIGHTING.** Bloknya 4x8 piksel, yaitu satu warp GPU Maxwell, jadi kesalahannya ada di program shader. Penantian (barrier) baru berlaku mulai siklus kedua. `uam` menjaga jarak itu, kecuali di depan instruksi yang menunggu semua barrier, seperti sesudah `rcp` / `rsq` yang dijaga `x == 0`. Hasilnya kadang dibaca sebelum ada. Shader pemilih bagian terang (`f7b82882ed8620f9`) lalu memakai 1/akar(terang), bukan akar(terang): bagian gelap menjadi sangat terang, dan blur menyebarkannya menjadi awan. Di `GlowPS` koordinat Y dua sampelnya salah: bintik. `schedule()` di `shaderpack.py` memperbaiki 213 tempat di semua shader. Bukti: dua kesalahan itu ditiru dengan sengaja di PC dan gambarnya sama dengan rekaman konsol; pemeriksa sementara menemukan 236 penantian terlalu cepat di paket lama dan 0 di paket baru.
- **Bayangan prajurit hilang dan muncul.** Jangkauan bayangan karakter melompat dari 1380 ke 940 dan 830 saat prajurit di layar melewati 50 dan 100, dan Soldier Detail menaikkan jumlah itu. Lompatannya dihapus (`0x508457`, `0x50846E`, `0x508473`, sekarang `LIVE`); di bawah beban jangkauannya mengecil sedikit demi sedikit. Daftar 50 karakter sekarang diisi yang terdekat (`hook_508970`), daftar benda peta boleh 256, bukan 128 (`hook_495af0`).
- **Framedrop dengan Draw Distance tinggi** (run17 / run18: 51-55 fps, thread game 17-19 ms, 12% di antaranya menelusuri objek peta). `hook_489500` menandai semua petak peta; sekarang hanya petak yang tersentuh segitiga pandang, dengan batas 6800 satuan, sejauh objek terlihat. Tekstur tanah (62 petak) ikut mengecil sampai 30 saat beban tinggi (`ground()`). Di PC: thread game 15-20% lebih ringan dengan jumlah draw yang sama.
- LSFG (Lossless Scaling) tidak dipasang: program berbayar tertutup untuk Windows / Vulkan, kodenya tidak boleh ikut NRO.

## Setelah run16

Perbaikan di bawah lulus uji di PC; hasilnya di konsol menunggu log run berikutnya.

- DYNAMIC LIGHTING berbintik kotak dan bergumpal di Switch: dugaan kompresi warna GPU **salah** (run17: tetap ada tanpa kompresi, perubahannya sudah dicabut). Penyebab sebenarnya ada di bawah "Setelah run17 dan run18".
- Framedrop Zhao Yun di Chang Ban terjadi di setelan normal (1000-1280 draw, 17,5 ms thread game ditambah 2,5 ms menunggu thread animasi), sedangkan `detail_load` hanya bekerja kalau Draw Distance atau Soldier Detail dinaikkan. Sekarang `g_room` boleh turun sampai -1: jarak objek, pohon, dan model prajurit mengecil sampai mendekati GRAPHIC DETAIL LOW milik game selama thread game di atas 15,6 ms, dan kembali di bawah 14,4 ms. Di PC, Chang Ban: draw sampai 32% lebih sedikit.
- Kode NEON: `v4()` lewat `memcpy` dipecah GCC menjadi register integer dan stack. `row()` / `mat_mul` di `native.h` memakai instruksi vektor langsung; `Track` memakai ulang pembagian antar kanal; prefetch di `408ba0` dan `583e10`.
- Uji di PC: `DW6_FRAMES=1` melepas batas 60 fps dan skrip pad menghitung frame, jadi pertempuran dimulai dalam sekitar 15 detik dan jeda PC tidak menggeser tombol.

## Setelah run14 dan run15

Teruji di PC, **belum dikonfirmasi di konsol**:

- DYNAMIC LIGHTING kasar di Switch: cahayanya gambar 160x90 yang diperbesar delapan kali secara bilinear, 8 bit per warna, di atas adegan yang diperkecil ke 70-90% karena GPU penuh. Sekarang target cahayanya 10 bit dan shader penggabungnya diganti `GlowPS` (B-spline bikubik dan dither, `runtime/shaders/post.hlsl`, `light()` di `post.h`). Shader yang menulis seluruh layar tidak lagi memakai gambar multisample (`ms_whole` di `gpu.h`), dan FXAA memakai versi konsol yang pendek.
- Bercak warna di rekaman: kesalahan render, lihat "Setelah run17 dan run18".
- Soldier Detail Highest dan markas musuh (Cao Pi di Xia Pi): dibatasi jumlah vertex di GPU. `detail_load` di `detail.cpp` mengatur jarak model halus menurut anggaran vertex, waktu GPU, dan waktu thread game. Uji di PC: `DW6_GPU_NS=<ns per vertex>`, `DW6_CPU_MS=<tambahan ms>`.
- Chang Ban dan Hu Lao Gate dibatasi CPU (run15: thread game 15-17,8 ms, 13% di antaranya menunggu pekerja animasi). Ditulis tangan di `native.h`: kurva animasi (`666270`, `667c20`), matriks tulang (`667190`, `6674b0`, `667820`), `410ed0`. Pencarian objek Direct3D, pemeriksaan tulang, dan pemberitahuan ke thread render dibuat lebih murah; `HINT` di `emit.py` mengambil objek berikutnya lebih awal.
- Cheat buka semua perwira tidak berpengaruh: mod memindahkan data perwira ke tabelnya sendiri, dan cheat menulis ke salinannya di save. Sekarang alamatnya diambil dari kode game (`4039DD`), dan cerita Musou Mode ikut dibuka. Cheat kuda dan senjata terbaik ada di `hook_42bed0` dan `hook_42bb50`; ujinya `DW6_REWARD=<frame>`.

## Mod

Fitur DLL mod ikut diterjemahkan ke kode native. 29 file sumbernya dikompilasi menjadi modul x86 kecil di alamat tetap `0xC00000` (`tools/mod/`, `runtime/mod/`), lalu dua putaran: (1) game asli + modul diterjemahkan dan bagian awal modul dijalankan sekali di PC, yang mencatat setiap perubahan kodenya (`build/mod/snapshot.txt`); (2) perubahan itu dipasang ke image EXE sebelum diterjemahkan, sehingga hook mod menjadi bagian dari fungsi game tanpa biaya tambahan. Saat game mulai, `overhaul.cpp` menjalankan awal modul lagi (tabel data) dan mencocokkan hash perubahan kodenya; kalau berbeda, folder `mods` tidak lengkap dan game berhenti dengan pesan. Fitur khusus PC (menu ImGui, HDR, SMAA, SDL) tidak ikut.

Penggantian file `mods/` (loose files, 9,6 GB, 7,9 GB di antaranya movie) ditangani langsung di lapisan file runtime.

### Fitur mod yang belum ada

| Fitur | Di mod | Catatan |
|---|---|---|
| Suara Jepang, tekstur HD | `voice_language`, `texture_replace` | Filenya tidak ada di folder mod user; tekstur HD 9,3 GB, terlalu besar untuk memori Switch |

Tidak relevan di Switch: HDR, ultrawide, mode jendela, battle di atas 60 fps, dukungan pad SDL, tab ReShade. Editor save dan impor save PS2 adalah alat launcher di PC.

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

## Setelah run23
- Garis bayangan panjang: bentuknya bergerigi seperti duri gada Xiahou Dun, mulai dari gada. Dugaan: shader bayangan berkulit (`48a06185...`) hanya mendeklarasikan 96 register matriks (32 tulang); bone di atas itu membaca register sisa di PC, tapi sampah dari ring buffer di Switch. `deko_gpu.cpp`: shader dengan pengalamatan relatif selalu mendapat 256 register. Tidak muncul di PC, jadi belum terbukti; cek run24.
- Tab Challenges (`options.cpp`, `tools/challenges_gen.py` membaca tabel mod, hanya baca) dan terjemahannya di `lang.cpp` antara tanda `challenges`; teks dirangkai saat digambar (kode `\x01` di `tr()`). Overlay + dan − sekarang bisa menggulir.
- Cheat `cheat_stages`: 45 catatan skenario di +0x2640, byte +0x10.
- `shadow_size` 3 = 3072 (pilihan). Biaya GPU di konsol belum diukur.
