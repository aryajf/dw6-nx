Rilis pertama Dynasty Warriors 6 untuk Nintendo Switch (homebrew, Atmosphere).

**Memasang:** salin `dw6-nx.nro` ke `sdmc:/switch/dw6-nx/`, di folder yang sama dengan file game dan folder `mods/`. File game tetap diperlukan; NRO ini tidak memuatnya. Buka hbmenu dengan menahan R saat membuka game apa pun, lalu pilih Dynasty Warriors 6.

**Kalau v1.0 yang lama sudah terpasang:** ganti file NRO-nya lewat kabel sekali ini. Versi lama hanya membandingkan nomor versi, jadi Update Game di dalamnya tidak melihat pembaruan ini. Sesudahnya Update Game mengenali rilis yang diganti.

**Baru**
- Menu utama: Start Game, Settings, Update Game, Exit Game, dengan musik dan layar loading.
- Settings enam halaman (Game, Graphics, Auras, Weapons, Cheats, Language) dengan keterangan untuk setiap opsi. Yang aman diubah saat bermain juga ada di menu + dan -.
- Graphics: FXAA atau SMAA, jarak pandang, detail prajurit, jarak kabut, bayangan lebih tajam dan stabil, sudut pandang kamera. Semuanya mati di awal.
- Auras: Aura Renbu, aura evolusi dengan petir atau api, berubah wujud saat Musou.
- Weapons: 16 senjata dan jurus alternatif, per perwira atau semuanya.
- Cheats: nyawa, Musou, dan Renbu penuh, kekuatan serangan, tanpa batas waktu, buka semua perwira, selalu dapat kuda terbaik, selalu dapat senjata terbaik (attack 100 dan 4 ability).
- Challenges, dengan senjata mythic dan kuda para raja.
- Ikon tombol Nintendo Switch, PlayStation, atau Xbox.
- Penajam movie.
- Menu dalam bahasa Inggris, Indonesia, Jepang, dan Cina. Teks di dalam game tetap Inggris.
- DYNAMIC LIGHTING bisa dinyalakan bersama ANTI-ALIASING.
- Update Game mengambil NRO terbaru dari repo ini. Selama repo private, buat token read-only dan simpan di `github_token.txt`; caranya ada di README.
- Perubahan di OPTIONS tersimpan sendiri.

**Diperbaiki**
- Layar pemain 2 hitam.
- Musik menu utama tidak mulai.
- Framedrop: animasi tulang, panggilan Direct3D, dan antrean ke GPU dibuat lebih ringan (Hu Lao Gate, Chang Ban, Xia Pi).
- Draw Distance dan Soldier Detail tinggi: jarak model halus sekarang menyesuaikan diri dengan beban GPU dan CPU.
- DYNAMIC LIGHTING: bintik kotak dan kabut putih di Switch. Penyebabnya shader yang kadang membaca hasil hitungan terlalu cepat.
- Bayangan prajurit yang hilang lalu muncul lagi di keramaian.
- Nama dan bar nyawa musuh yang tembus gerbang, tenda, dan pohon saat ANTI-ALIASING menyala.
- Bayangan pohon dan bendera yang muncul tiba-tiba saat kamera berputar.
- Pantulan air saat ANTI-ALIASING menyala: benda di belakang tidak lagi tergambar di depan.
- Resolusi adegan: FXAA atau SMAA sekarang menggantikan ANTI-ALIASING (tidak dihitung dua kali), SMAA jauh lebih ringan, resolusi berubah dalam langkah kecil, dan gambar yang diperbesar dipertajam.
- Framedrop di kerumunan (Xia Pi, Yellow Turban): bagian model dan tanah di luar layar tidak lagi digambar, dan bayangan, penajam, SMAA, serta animasi prajurit lebih ringan untuk GPU. Kualitas gambar tidak diturunkan.
- Garis bayangan panjang dari senjata karakter (gada Xiahou Dun di Yellow Turban): matriks tulang untuk bayangan karakter sekarang dikirim ke GPU lengkap, tidak terpotong. Menurut analisis ini penyebabnya di GPU Switch; di PC garisnya tidak pernah muncul, jadi belum terbukti sembuh sebelum dicoba di konsol.
- Tab baru CHALLENGES di Settings dan di menu + dan −: cara mendapatkan mythic weapon dan kuda raja dari mod, dalam empat bahasa.
- Cheat baru UNLOCK ALL STAGES (semua pertempuran Free Mode).
- Bayangan baru tingkat ULTRA (3072), pilihan; bawaan tidak berubah. Belum diukur di konsol.
- Draw Distance tinggi lebih ringan untuk CPU.
- Saat pertempuran terlalu ramai, objek dan prajurit yang jauh disederhanakan sementara, juga di setelan normal; animasi tulang lebih ringan.
- Cheat buka semua perwira sekarang benar-benar membuka semuanya, di Free Mode dan Musou Mode.
- Suara pilihan menu yang hilang.
- Force close saat memilih warhorse di Camp dan Preparation.
- Framedrop saat memilih karakter di Story Mode.
- Tekstur aneh di antara briefing dan movie.

**Yang perlu diketahui**
- Jarak pandang, detail prajurit, jarak kabut, bayangan tajam, SMAA, dan DYNAMIC LIGHTING menambah beban. Kalau fps turun, matikan jarak pandang lebih dulu.
- Perbaikan framedrop, bayangan, bar nyawa, air, dan resolusi di atas sudah diuji di PC, belum di konsol.
