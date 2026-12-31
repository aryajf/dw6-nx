# Dynasty Warriors 6 untuk Switch (DW6-NX)

Port native Dynasty Warriors 6 (PC) + mod DW6 Overhaul 2.0 ke Nintendo Switch homebrew, lewat recompile statis x86 -> C++ -> AArch64 dan renderer deko3d.

**Status v1.0: jalan di Switch dengan movie bersuara dan fitur mod. Pertempuran di run10 (720p) rata-rata 59,6 fps, terendah 55,2. Menu utama sebelum game, layar loading, Update Game, dan perbaikan setelah run11 baru teruji di PC.** Rincian per tahap ada di [PLAN.MD](PLAN.MD).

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

`build_nro.sh` juga memasukkan `shaders.pak`, gambar, dan musik menu ke dalam NRO (romfs), serta nama, author, versi (dari file `VERSION`), dan ikon. Gambar menu dan splash dibuat dari `assets/*.png` dengan `$PY tools/launcher_assets.py <Tinos-BoldItalic.ttf>`; hasilnya di `assets/launcher/` sudah ikut di repo. Paket Switch tambahan: `switch-curl`.

Secara bawaan NRO memakai pustaka deko3d versi pemeriksa, yang mencatat kesalahan GPU ke log. Untuk rilis: `DEKO=deko3d bash tools/build_nro.sh deko`.

## Uji di PC

```bash
bash tools/build_host.sh 6
DW6_SPEED=2 bash tools/play.sh nama 45 "start@4000+200 a@7000+200" 5000   # sesi berskrip; gambar di build/play/nama/shots.png
bash tools/difftest.sh 400 11 3         # bandingkan dengan x86 asli
bash tools/difftest.sh 200 5 2 a64      # sama, untuk kode AArch64 di emulator
bash tools/difftest.sh native 1 150     # fungsi tulisan tangan di native.h; tambahkan a64 untuk versi NEON
```

Variabel lain: `DW6_CHECK=1` mencatat jumlah panggilan API per frame dan memeriksa rentang indeks; `DW6_NOLIMIT=<detik>` melepas pembatas 60 fps mulai detik itu; `DW6_PROF=<detik>` memprofil, dibaca dengan `tools/prof.py build/play/nama`; tambah `DW6_PROF_WORKERS=1` untuk thread selain thread game; `DW6_NOMOVIE=1` melewati movie; `DW6_TRACE` mencatat draw call; `DW6_PAD2` naskah kontroler kedua; `DW6_INI="nama=nilai ..."` setelan baru untuk sesi itu; `GAME_DIR` folder game yang dipakai; `DW6_MODSKIP` melewati file mod tertentu; `DW6_NULL=1` berhenti di akses pointer nol; `DW6_STACK=1` mencatat tumpukan panggilan; `DW6_SNDLOG=1` mencatat setiap suara; `DW6_WAV=<file>` menulis hasil mixer (PCM 16 bit stereo 48 kHz); `DW6_LAUNCHER=1` menampilkan menu utama (tanpa ini sesi PC langsung ke game); `DW6_UPDATE_API=<url>` server pengganti GitHub untuk menguji Update Game, `DW6_CA=<file>` sertifikatnya. `tools/hotlist.py` membuat ulang `tools/recomp/hot.txt` dari profil.

Movie memakai FFmpeg: paket `switch-ffmpeg` untuk Switch dan FFmpeg ucrt64 untuk PC, keduanya di `toolchain/`.

## Memasang di Switch

`output/switch/dw6-nx/` sudah berisi semua yang perlu: `dw6-nx.nro` (shader ada di dalamnya; `shaders.pak` tidak perlu disalin lagi), `DW6_WIN.exe`, `LINKDATA_UK.BIN`, `LINKDATA_UK.IDX`, `bgm/`, `movie/` (4,8 GB, 3,1 GB di antaranya movie) dan `mods/` (1,8 GB isi mod, ditambah 7,9 GB `mods/movie/`). Tanpa `movie/` game tetap jalan dan movie dilewati. `mods/movie/` boleh dihapus untuk menghemat tempat; movie asli yang dipakai. `dinput8.dll` tidak dipakai.

1. Salin folder `output/switch/dw6-nx` ke `sdmc:/switch/`, jadi `sdmc:/switch/dw6-nx/dw6-nx.nro`.
2. Tahan R sambil membuka game apa pun sampai hbmenu muncul, lalu pilih Dynasty Warriors 6.

Untuk memperbarui versi yang sudah terpasang cukup ganti `dw6-nx.nro`, atau pakai Update Game di menu utama. Dari build sebelum fitur mod (1231-1730 atau lebih lama), salin juga folder baru di `mods/`: `bgm`, `guests`, `horses`, `movesets`, `mythic`, `outfits`, `ps2` (1,4 GB), dan `ui`. `mods/movie/` boleh dihapus, folder `mods/` lainnya wajib lengkap; tanpa itu game berhenti dengan pesan.

### Menu utama

Sebelum game mulai ada menu **Start Game, Settings, Update Game, Exit Game**. Atas/bawah memilih, A membuka, B kembali. Start Game menampilkan layar loading, lalu movie KOEI. Settings mengubah nilai di `dw6-nx.ini` (resolusi, resolusi dinamis, kualitas anti-aliasing, mod, movie, getar, arah kamera, FPS).

**Update Game** mencari rilis terbaru di `github.com/aryajf/dw6-nx`, mengunduh `dw6-nx.nro`, memeriksa ukuran dan SHA-256-nya, lalu mengganti NRO yang terpasang. Game menutup sesudahnya dan perlu dibuka lagi. Folder `mods/`, `movie/`, dan save tidak disentuh.

Selama repo ini private, GitHub hanya menjawab dengan token:

1. GitHub > Settings > Developer settings > Fine-grained tokens > Generate new token.
2. Repository access: Only select repositories > `dw6-nx`. Permissions: Contents > Read-only. Jangan beri izin lain.
3. Simpan token itu sebagai satu baris di `sdmc:/switch/dw6-nx/github_token.txt`.

Token tersimpan sebagai teks biasa di kartu SD; jangan bagikan file itu, dan cabut tokennya di GitHub kalau kartu hilang.

### Tombol dan setelan

Tombol: A konfirmasi/musou, B kembali/lompat, Y serang, X charge, analog kanan kamera, + Start, - Back. Setelan grafis awal ada di `dw6-nx.ini`, dibuat saat pertama jalan. Perubahan di menu OPTIONS game (grafis, suara, peta, subtitle) tersimpan sendiri di `save/options.dat` satu detik setelah diubah dan sesudah itu menggantikan nilai awal di ini; hapus file itu untuk kembali ke ini. Resolusi selalu dari ini. Pengaturan tombol dan kemajuan permainan tetap perlu OPTIONS > SAVE/LOAD. Save ada di `save/`.

Tekan **+ dan - bersamaan** untuk membuka menu DW6-NX: tampilan FPS, kekuatan getar, dan CONTROLLERS (layar kontroler sistem, tekan A). Atas/bawah memilih, kiri/kanan mengubah, B menutup dan menyimpan. Game tidak berhenti selama menu terbuka.

Entri yang selalu berlaku di `dw6-nx.ini`:

- `show_fps=1`: baris FPS, waktu per frame, dan waktu CPU thread game di kiri atas.
- `rumble=50`: kekuatan getar, 0 sampai 100.
- Clock CPU tidak diatur game; pakai sys-clk atau Horizon OC bila perlu.
- `profile=1`: menulis `prof/NN.txt` tiap 30 detik untuk mencari kode yang lambat (biaya sekitar 1%).
- `invert_camera_x`, `invert_camera_y`: membalik arah kamera. Bawaan (0): kamera mengikuti arah stik.
- `movies=1`: memutar movie; 0 melewatinya.

Entri kualitas gambar: `light_haze=1` menggambar asap di belakang menu (misalnya SELECT STORY) dengan setengah resolusi, `dynamic_resolution=1` menurunkan resolusi adegan 3D saat GPU tidak sampai 60 fps (antarmuka tetap 720p; persennya tampil di baris FPS), `scene_scale_min=70` batas terendahnya dalam persen, `anisotropy=4` batas filter tekstur miring.

Entri fitur mod: `outfit_unlock=1`, `challenges=0`, `renbu_hold=1`, `musou_glow=0`, `tome_aura=1`, `evolved_aura=1` (0 mati, 1 petir).

Entri untuk mod dan kinerja: `mods=1` memakai folder `mods/`, `mod_movies=1` memakai movie HD, `movie_hardware=1` memakai dekoder video Switch, `render_thread=1` menjalankan bagian grafis di thread sendiri (0 = cara lama), `msaa=4` atau `2` jumlah sampel saat ANTI-ALIASING menyala. `antialiasing` hanya berlaku selama belum ada save.

## Dua pemain dan kontroler

- Satu pemain: semua kontroler berfungsi; yang terakhir dipakai menjadi pemain 1.
- Dua pemain: di Free Mode, saat ada tulisan "2P PRESS START" (pilih karakter atau menu persiapan), tekan + di kontroler kedua.
- Mode handheld: konsol dengan Joy-Con terpasang adalah pemain 1, kontroler nirkabel pemain 2.
- Saat Joy-Con dilepas dari konsol, layar kontroler sistem terbuka dengan dua tempat. Tiap tempat menerima satu Pro Controller, sepasang Joy-Con, atau satu Joy-Con. Layar yang sama terbuka kalau ada pemain tanpa kontroler, dan bisa dibuka dari menu + dan -.
- Satu Joy-Con dipegang menyamping: tombol mengikuti posisinya, SL/SR = L/R, ZL/ZR = ZR, + atau - = Start, tekan stik = panggil kuda. Tidak ada stik kamera.

## Melaporkan hasil uji

Taruh `dw6-nx.log` dan folder `prof/` (serta `shaders_missing/` kalau ada) dari `sdmc:/switch/dw6-nx/` ke `testing_logs/runN/` sebelum menjalankan game lagi, karena log ditimpa setiap kali mulai (log sebelumnya disimpan sebagai `dw6-nx.old.log`). Baca profilnya dengan `tools/prof.py testing_logs/runN/prof/NN.txt`; ELF tiap build disimpan di `build/a64/elf/`, jangan dihapus selama lognya masih dipakai. Sertakan catatan singkat: layar terakhir yang terlihat, mode docked atau handheld.

## Rilis

1. Naikkan versi di `VERSION`, build NRO dengan `DEKO=deko3d`, uji, commit, push `main`.
2. `bash tools/release.sh v1.1`. Skrip menaruh NRO di branch sementara `nro` dan mendorong tag; `.github/workflows/release.yml` membuat rilisnya, memeriksa file yang terunggah, lalu menghapus branch itu. Branch `nro` yang masih ada berarti rilis gagal: lihat tab Actions.

Nama file di rilis harus `dw6-nx.nro`, karena itu yang dicari Update Game.

## Catatan hukum

NRO dan `build/gen` berisi kode turunan dari EXE game. Pakai sendiri, jangan dibagikan; repo dan rilisnya harus tetap private. Kode runtime dan alat di repo ini tidak memuat file game. Font menu: Tinos (SIL Open Font License).
