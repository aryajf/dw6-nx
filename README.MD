# Dynasty Warriors 6 untuk Switch (DW6-NX)

Port native Dynasty Warriors 6 (PC) + mod DW6 Overhaul 2.0 ke Nintendo Switch homebrew, lewat recompile statis x86 -> C++ -> AArch64 dan renderer deko3d.

**Status v1.0: jalan di Switch dengan movie bersuara dan fitur mod. Pertempuran di run10 (720p) rata-rata 59,6 fps, terendah 55,2. Menu utama sudah jalan di konsol (run12, run13). Opsi gambar, aura, senjata, cheat, bahasa, dan perbaikan setelah run15 baru teruji di PC.** Rincian per tahap ada di [PLAN.MD](PLAN.MD).

## Fitur

### Versi Switch

- **Native:** kode x86 game diterjemahkan ke AArch64 dan grafisnya memakai deko3d, tanpa emulator. Target 60 fps, 720p di handheld atau 1080p di dock. Di kerumunan besar fps masih bisa turun di bawah 60.
- **Menu utama:** Start Game, Settings, Update Game (versi terbaru dari GitHub), dan Exit Game, dengan musik dan layar loading. Bahasa Inggris, Indonesia, Jepang, dan Cina; teks di dalam game tetap Inggris.
- **Kontrol:** 1 atau 2 pemain dengan layar terbagi, Joy-Con atau Pro Controller, ikon tombol Nintendo, PlayStation, Xbox, atau keyboard, kekuatan getar, dan arah kamera yang bisa dibalik. Tombol + dan - bersamaan membuka menu cepat saat bermain.
- **Grafis:** resolusi dinamis, FXAA, SMAA, atau anti-aliasing 2x/4x, Dynamic Lighting, bayangan dinamis, jarak pandang, detail prajurit, jarak kabut, ketajaman bayangan, 5 sudut kamera, penajam movie, dan penampil FPS.
- **Cheat:** nyawa, Musou, dan Renbu selalu penuh, serangan 2x, 5x, atau sekali pukul, tanpa batas waktu, selalu dapat kuda dan senjata terbaik, dan buka semua perwira.

### Dari DW6 Overhaul

- **Perwira versi PS2** dengan jurus, senjata, dan Musou Mode sendiri: Zhang He, Cao Pi, Taishi Ci, Ling Tong, Ma Chao, dan Yue Ying.
- **Perwira tambahan:** Meng Huo, Jiang Wei, Da Qiao, Orochi, Orochi X, Da Ji, Kiyomori Taira, Sun Wukong, Tadakatsu Honda, dan Keiji Maeda.
- **Stage:** lima peta PS2 (Jiang Dong, He Bei, Tong Gate, Ru Xu Kou, Jie Ting) dan pertempuran PS2.
- **Kostum:** 240 kostum tambahan untuk 41 perwira, ditambah 27 untuk perwira tambahan.
- **Challenges** dengan hadiah senjata mythic dan kuda para raja. Demonic Red Hare dan Matsukaze punya model sendiri.
- **Efek:** Aura Renbu, aura evolusi petir atau api, aura Tome, cahaya saat Musou penuh, dan berubah wujud saat Musou. Renbu bisa ditahan di tingkat tertinggi.
- **Movie 60 fps** dan musik pertempuran tambahan.
- **16 senjata dan jurus alternatif** dari Dynasty Warriors 8, dipilih per perwira:

| Perwira | Senjata | Perwira | Senjata |
|---|---|---|---|
| Lu Bu | Halberd | Xiahou Yuan | Bow and Rod |
| Guan Ping | Great Sword | Dong Zhuo | Bombs |
| Wei Yan | Double Voulge | Sun Shang Xiang | Wheels |
| Xiahou Dun | Podao | Taishi Ci | Twin Rods |
| Dian Wei | Axe | Ling Tong | Nunchaku |
| Lu Xun | Twin Swords | Zhen Ji | Flute |
| Sun Ce | Tonfas | Zhou Tai | Curved Sword |
| Huang Zhong | Bow | Da Qiao | Staff |

Isi mod ini berasal dari folder `mods/`, yang tidak ada di repo.

### Tidak tersedia di Switch

Suara Jepang (filenya tidak disertakan), tekstur HD (terlalu besar untuk memori Switch), HDR, layar ultrawide, dan pertempuran di atas 60 fps.

## Yang dibutuhkan

- `DW6_WIN.exe` versi PC Inggris (timestamp 0x48B40000) beserta datanya, milik sendiri.
- Switch dengan Atmosphere. Jalankan lewat mode memori penuh: tahan R saat membuka game apa pun, lalu pilih Dynasty Warriors 6. Mode applet (Album) tidak cukup memorinya.

## Build

Semua alat ada di `toolchain/` (lokal, tidak mengubah Windows). Dari Git Bash di folder proyek:

```bash
PY=toolchain/venv/Scripts/python.exe
EXE="GAME/Dynasty Warriors 6/DW6_WIN.exe"
bash tools/mod/regen.sh                                           # hanya setelah mengubah tools/mod atau runtime/mod: modul mod + dua putaran terjemahan, ~8 menit
$PY tools/recomp/analyze.py "$EXE" build/analysis.json            # ~10 detik
$PY tools/recomp/emit.py "$EXE" build/analysis.json build/gen     # ~13 detik
$PY tools/recomp/sm2glsl.py exe "$EXE" build/shaders              # shader di dalam EXE
$PY tools/recomp/sm2glsl.py bin build/shaders_seen build/shaders_run   # shader rekaman sesi PC / konsol
$PY tools/recomp/shaderpack.py output/switch/dw6-nx/shaders.pak build/shaders build/shaders_run build/shaders_builtin
bash tools/build_code.sh 4                                        # ~5 menit, hanya yang berubah
bash tools/build_nro.sh deko                                      # hasil: output/switch/dw6-nx/dw6-nx.nro
```

`build_nro.sh` juga memasukkan `shaders.pak`, gambar, ikon tombol, dan musik menu ke dalam NRO (romfs), serta nama, author, versi (dari file `VERSION`), dan ikon. Gambar menu dan splash dibuat dari `assets/*.png` dengan `$PY tools/launcher_assets.py <Tinos-BoldItalic.ttf>`; ikon tombol dengan `$PY tools/button_icons.py <MPLUSRounded1c-ExtraBold.ttf>`; huruf Jepang dan Cina dengan `$PY tools/lang_fonts.py` (jalankan lagi setelah mengubah teks di `lang.cpp`, karena hanya huruf yang dipakai yang ikut); hasilnya di `assets/launcher/` sudah ikut di repo. Shader FXAA, SMAA, dan penajam movie (`runtime/shaders/post.hlsl`) dikompilasi `$PY tools/post_shaders.py`; sesudahnya jalankan `sm2glsl.py bin` dan `shaderpack.py` lagi. Paket Switch tambahan: `switch-curl`.

Secara bawaan NRO memakai pustaka deko3d versi pemeriksa, yang mencatat kesalahan GPU ke log. Untuk rilis: `DEKO=deko3d bash tools/build_nro.sh deko`.

## Uji di PC

```bash
bash tools/build_host.sh 6
DW6_SPEED=2 bash tools/play.sh nama 45 "start@4000+200 a@7000+200" 5000   # sesi berskrip; gambar di build/play/nama/shots.png
bash tools/difftest.sh 400 11 3         # bandingkan dengan x86 asli
bash tools/difftest.sh 200 5 2 a64      # sama, untuk kode AArch64 di emulator
bash tools/difftest.sh native 1 150     # fungsi tulisan tangan di native.h; tambahkan a64 untuk versi NEON
```

Variabel lain: `DW6_CHECK=1` mencatat jumlah panggilan API per frame dan memeriksa rentang indeks; `DW6_NOLIMIT=<detik>` melepas pembatas 60 fps mulai detik itu; `DW6_PROF=<detik>` memprofil, dibaca dengan `tools/prof.py build/play/nama`; tambah `DW6_PROF_WORKERS=1` untuk thread selain thread game; `DW6_NOMOVIE=1` melewati movie; `DW6_TRACE` mencatat draw call; `DW6_PAD2` naskah kontroler kedua; `nama=nilai@ms` di dalam naskah mengubah setelan pada saat itu; `DW6_INI="nama=nilai ..."` setelan baru untuk sesi itu; `GAME_DIR` folder game yang dipakai; `DW6_MODSKIP` melewati file mod tertentu; `DW6_NULL=1` berhenti di akses pointer nol; `DW6_STACK=1` mencatat tumpukan panggilan; `DW6_SNDLOG=1` mencatat setiap suara; `DW6_WAV=<file>` menulis hasil mixer (PCM 16 bit stereo 48 kHz); `DW6_LAUNCHER=1` menampilkan menu utama (tanpa ini sesi PC langsung ke game); `DW6_UPDATE_API=<url>` server pengganti GitHub untuk menguji Update Game, `DW6_CA=<file>` sertifikatnya. `tools/hotlist.py` membuat ulang `tools/recomp/hot.txt` dari profil.

Movie memakai FFmpeg: paket `switch-ffmpeg` untuk Switch dan FFmpeg ucrt64 untuk PC, keduanya di `toolchain/`.

## Memasang di Switch

`output/switch/dw6-nx/` sudah berisi semua yang perlu: `dw6-nx.nro` (shader ada di dalamnya; `shaders.pak` tidak perlu disalin lagi), `DW6_WIN.exe`, `LINKDATA_UK.BIN`, `LINKDATA_UK.IDX`, `bgm/`, `movie/` (4,8 GB, 3,1 GB di antaranya movie) dan `mods/` (1,8 GB isi mod, ditambah 7,9 GB `mods/movie/`). Tanpa `movie/` game tetap jalan dan movie dilewati. `mods/movie/` boleh dihapus untuk menghemat tempat; movie asli yang dipakai. `dinput8.dll` tidak dipakai.

1. Salin folder `output/switch/dw6-nx` ke `sdmc:/switch/`, jadi `sdmc:/switch/dw6-nx/dw6-nx.nro`.
2. Tahan R sambil membuka game apa pun sampai hbmenu muncul, lalu pilih Dynasty Warriors 6.

Untuk memperbarui versi yang sudah terpasang cukup ganti `dw6-nx.nro`, atau pakai Update Game di menu utama. Dari build sebelum fitur mod (1231-1730 atau lebih lama), salin juga folder baru di `mods/`: `bgm`, `guests`, `horses`, `movesets`, `mythic`, `outfits`, `ps2` (1,4 GB), dan `ui`. `mods/movie/` boleh dihapus, folder `mods/` lainnya wajib lengkap; tanpa itu game berhenti dengan pesan.

### Menu utama

Sebelum game mulai ada menu **Start Game, Settings, Update Game, Exit Game**. Atas/bawah memilih, A membuka, B kembali. Start Game menampilkan layar loading, lalu movie KOEI.

Settings punya enam halaman, dipindah dengan L dan R; tiap entri punya keterangan singkat di bawah daftar, dan nilainya disimpan di `dw6-nx.ini`:

- **Game**: mod, Challenges, movie, movie 60 fps, ketajaman movie, getar, arah kamera, ikon tombol, FPS.
- **Graphics**: resolusi, resolusi dinamis, kualitas anti-aliasing, penghalus tepi (FXAA atau SMAA), jarak pandang, detail prajurit, jarak kabut, ketajaman bayangan, bayangan stabil, sudut pandang kamera. Bawaannya sama dengan game asli.
- **Auras**: Aura Renbu, aura evolusi (petir, api, atau keduanya), berubah wujud, cahaya Musou penuh, aura Tome, Renbu tertahan.
- **Weapons**: 16 senjata dan jurus alternatif dari Dynasty Warriors 8, satu per perwira atau semuanya. Hanya di sini, karena data senjata dibaca sekali saat game mulai.
- **Cheats**: nyawa, Musou, dan Renbu penuh, kekuatan serangan, tanpa batas waktu, selalu dapat kuda terbaik, selalu dapat senjata terbaik, buka semua perwira. Dua yang di tengah memperbaiki setiap kuda dan senjata yang dimenangkan (kuda: fisik "heavenly", tumbuh di semua sifat; senjata: attack 100 dan 4 ability), tidak menambah jumlahnya. Yang terakhir membuka perwira di Free Mode dan cerita di Musou Mode; hanya di sini, karena mengubah save dan tidak bisa ditarik kembali.
- **Language**: English (bawaan), Bahasa Indonesia, Jepang, Cina (aksara sederhana). Berlaku untuk menu port ini: menu utama, Settings, Update Game, dan menu + dan -. Teks di dalam game tetap Inggris, karena data game yang dipakai (`LINKDATA_UK`) hanya berisi bahasa itu.

**Update Game** mencari rilis terbaru di `github.com/aryajf/dw6-nx`, mengunduh `dw6-nx.nro`, memeriksa ukuran dan SHA-256-nya, lalu mengganti NRO yang terpasang. Kalau versinya sama tetapi file rilisnya sudah diganti (SHA-256 berbeda), update tetap ditawarkan. Game menutup sesudahnya dan perlu dibuka lagi. Folder `mods/`, `movie/`, dan save tidak disentuh.

Selama repo ini private, GitHub hanya menjawab dengan token:

1. GitHub > Settings > Developer settings > Fine-grained tokens > Generate new token.
2. Repository access: Only select repositories > `dw6-nx`. Permissions: Contents > Read-only. Jangan beri izin lain.
3. Simpan token itu sebagai satu baris di `sdmc:/switch/dw6-nx/github_token.txt`.

Token tersimpan sebagai teks biasa di kartu SD; jangan bagikan file itu, dan cabut tokennya di GitHub kalau kartu hilang.

### Tombol dan setelan

Tombol: A konfirmasi/musou, B kembali/lompat, Y serang, X charge, analog kanan kamera, + Start, - Back. Setelan grafis awal ada di `dw6-nx.ini`, dibuat saat pertama jalan. Perubahan di menu OPTIONS game (grafis, suara, peta, subtitle) tersimpan sendiri di `save/options.dat` satu detik setelah diubah dan sesudah itu menggantikan nilai awal di ini; hapus file itu untuk kembali ke ini. Resolusi selalu dari ini. Pengaturan tombol dan kemajuan permainan tetap perlu OPTIONS > SAVE/LOAD. Save ada di `save/`.

Tekan **+ dan - bersamaan** untuk membuka menu DW6-NX: tampilan FPS, getar, ikon tombol, Graphics, Auras, Cheats, Language, dan Controllers (layar kontroler sistem). Atas/bawah memilih, kiri/kanan mengubah, A membuka halaman, B kembali atau menutup dan menyimpan. Game tidak berhenti selama menu terbuka. Semua isinya aman diubah di tengah pertempuran. Jarak pandang, jarak kabut, ketajaman bayangan, dan berubah wujud berlaku mulai pertempuran berikutnya; keterangannya menyebutkan itu.

DYNAMIC LIGHTING di OPTIONS > GRAPHICS bisa dinyalakan bersama ANTI-ALIASING; game aslinya mengunci yang satu saat yang lain menyala.

Entri yang selalu berlaku di `dw6-nx.ini`:

- `show_fps=1`: baris FPS, waktu per frame, dan waktu CPU thread game di kiri atas.
- `rumble=50`: kekuatan getar, 0 sampai 100.
- Clock CPU tidak diatur game; pakai sys-clk atau Horizon OC bila perlu.
- `profile=1`: menulis `prof/NN.txt` tiap 30 detik untuk mencari kode yang lambat (biaya sekitar 1%).
- `invert_camera_x`, `invert_camera_y`: membalik arah kamera. Bawaan (0): kamera mengikuti arah stik.
- `movies=1`: memutar movie; 0 melewatinya.

Entri kualitas gambar: `light_haze=1` menggambar asap di belakang menu (misalnya SELECT STORY) dengan setengah resolusi, `dynamic_resolution=1` menurunkan resolusi adegan 3D saat GPU tidak sampai 60 fps (antarmuka tetap 720p; persennya tampil di baris FPS), `scene_scale_min=70` batas terendahnya dalam persen, `anisotropy=4` batas filter tekstur miring.

Ikon tombol di menu game: `button_icons=1` Nintendo Switch, 2 PlayStation, 3 Xbox, 0 tombol keyboard seperti aslinya. Ikon mengikuti letak tombol: A di Switch (kanan) sama dengan lingkaran di PlayStation dan B di Xbox. Tutorial di dalam pertempuran tetap menyebut tombol keyboard.

Opsi gambar, semuanya mati di bawaan: `edge_smoothing` (1 FXAA, 2 SMAA), `movie_sharpness` (1 ringan, 2 kuat), `camera_view` (0 dekat, 1 normal, sampai 4 paling lebar), `draw_distance` (1 jauh, 2 sangat jauh; satu pemain), `soldier_detail` (1, 2; satu pemain), `fog_reach` (1 1,5x, 2 2x, 3 3x), `shadow_size` (1 1536, 2 2048), `shadow_steady=1`. `language`: 0 Inggris, 1 Indonesia, 2 Jepang, 3 Cina. Jarak pandang kira-kira menggandakan jumlah draw call di Hu Lao Gate, jadi opsi itu yang paling mungkin menurunkan fps. Di Switch jarak model halus (prajurit, benda, pohon) mengecil sendiri saat GPU atau CPU tidak sampai 60 fps dan kembali saat ada waktu lagi.

Entri fitur mod: `outfit_unlock=1`, `challenges=0`, `renbu_hold=1`, `renbu_aura=1`, `musou_glow=0`, `tome_aura=1`, `evolved_aura=1` (0 mati, 1 petir, 2 api, 3 keduanya), `transform=0` (1 selama Musou, 2 Musou dan Tome, 3 tombol Musou), `set_<perwira>=0` senjata alternatif, `cheat_health`, `cheat_musou`, `cheat_renbu`, `cheat_time`, `cheat_officers`, `cheat_horse`, `cheat_weapon`, dan `cheat_attack` (0 normal, 1 2x, 2 5x, 3 sekali pukul).

Entri untuk mod dan kinerja: `mods=1` memakai folder `mods/`, `mod_movies=1` memakai movie HD, `movie_hardware=1` memakai dekoder video Switch, `render_thread=1` menjalankan bagian grafis di thread sendiri (0 = cara lama), `msaa=4` atau `2` jumlah sampel saat ANTI-ALIASING menyala. `antialiasing` hanya berlaku selama belum ada save.

## Dua pemain dan kontroler

- Satu pemain: semua kontroler berfungsi; yang terakhir dipakai menjadi pemain 1.
- Dua pemain: di Free Mode, saat ada tulisan "2P PRESS +" (pilih karakter atau menu persiapan), tekan + di kontroler kedua.
- Mode handheld: konsol dengan Joy-Con terpasang adalah pemain 1, kontroler nirkabel pemain 2.
- Saat Joy-Con dilepas dari konsol, layar kontroler sistem terbuka dengan dua tempat. Tiap tempat menerima satu Pro Controller, sepasang Joy-Con, atau satu Joy-Con. Layar yang sama terbuka kalau ada pemain tanpa kontroler, dan bisa dibuka dari menu + dan -.
- Satu Joy-Con dipegang menyamping: tombol mengikuti posisinya, SL/SR = L/R, ZL/ZR = ZR, + atau - = Start, tekan stik = panggil kuda. Tidak ada stik kamera.

## Melaporkan hasil uji

Taruh `dw6-nx.log` dan folder `prof/` (serta `shaders_missing/` kalau ada) dari `sdmc:/switch/dw6-nx/` ke `testing_logs/runN/` sebelum menjalankan game lagi, karena log ditimpa setiap kali mulai (log sebelumnya disimpan sebagai `dw6-nx.old.log`). Baca profilnya dengan `tools/prof.py testing_logs/runN/prof/NN.txt`; ELF tiap build disimpan di `build/a64/elf/`, jangan dihapus selama lognya masih dipakai. Sertakan catatan singkat: layar terakhir yang terlihat, mode docked atau handheld.

## Rilis

1. Naikkan versi di `VERSION`, build NRO dengan `DEKO=deko3d`, uji, commit, push `main`.
2. `bash tools/release.sh v1.1`. Skrip menaruh NRO di branch sementara `nro` dan mendorong tag; `.github/workflows/release.yml` membuat rilisnya, memeriksa file yang terunggah, lalu menghapus branch itu. Branch `nro` yang masih ada berarti rilis gagal: lihat tab Actions.
3. Mengganti isi rilis yang sudah ada: `REPLACE=1 bash tools/release.sh v1.0`. Tag dipindah ke commit sekarang, NRO dan catatannya diganti.

Nama file di rilis harus `dw6-nx.nro`, karena itu yang dicari Update Game.

## Catatan hukum

NRO dan `build/gen` berisi kode turunan dari EXE game. Pakai sendiri, jangan dibagikan; repo dan rilisnya harus tetap private. Kode runtime dan alat di repo ini tidak memuat file game. Font menu: Tinos dan Noto Sans CJK; font ikon tombol: M PLUS Rounded 1c (semuanya SIL Open Font License). SMAA: Jimenez dkk., lisensi di `runtime/shaders/LICENSE-SMAA.txt`.
