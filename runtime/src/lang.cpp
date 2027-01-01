// Texts of the menus in the other languages, and the letters. After a change here run tools/lang_fonts.py: the pictures with the Japanese
// and Chinese letters hold only the ones that are used. A number in a text is written as #.
#include <algorithm>
#include <cstring>
#include <unordered_map>
#include "launcher.h"
#include "options.h"

namespace {
struct Text { const char *en, *id, *ja, *zh; };
const Text kTexts[] = {
  {"Start Game", "Mulai Game", "ゲーム開始", "开始游戏"},
  {"Settings", "Pengaturan", "設定", "设置"},
  {"Update Game", "Perbarui Game", "アップデート", "更新游戏"},
  {"Exit Game", "Keluar", "終了", "退出游戏"},
  {"Game", "Game", "ゲーム", "游戏"},
  {"Graphics", "Grafis", "グラフィック", "画面"},
  {"Auras", "Aura", "オーラ", "光环"},
  {"Weapons", "Senjata", "武器", "武器"},
  {"Cheats", "Cheat", "チート", "作弊"},
  {"Language", "Bahasa", "言語", "语言"},
  {"Controllers", "Kontroler", "コントローラー", "手柄"},
  {"Menu", "Menu", "メニュー", "菜单"},
  {"Open", "Buka", "開く", "打开"},
  {"Selected", "Dipilih", "選択中", "已选择"},
  {"Off", "Mati", "オフ", "关"},
  {"On", "Nyala", "オン", "开"},
  {"Normal", "Normal", "標準", "标准"},
  {"High", "Tinggi", "高", "高"},
  {"Highest", "Tertinggi", "最高", "最高"},
  {"Light", "Ringan", "弱", "弱"},
  {"Strong", "Kuat", "強", "强"},
  {"Far", "Jauh", "遠い", "远"},
  {"Very Far", "Sangat Jauh", "とても遠い", "很远"},
  {"Sharp", "Tajam", "鮮明", "清晰"},
  {"Sharpest", "Paling Tajam", "最も鮮明", "最清晰"},
  {"Near", "Dekat", "近い", "近"},
  {"Wide", "Lebar", "広い", "宽"},
  {"Wider", "Lebih Lebar", "より広い", "更宽"},
  {"Widest", "Paling Lebar", "最も広い", "最宽"},
  {"Keyboard", "Keyboard", "キーボード", "键盘"},
  {"Lightning", "Petir", "稲妻", "闪电"},
  {"Flames", "Api", "炎", "火焰"},
  {"Both", "Keduanya", "両方", "两者"},
  {"In Musou", "Saat Musou", "無双中", "无双时"},
  {"Musou, Tome", "Musou, Kitab", "無双・秘伝書", "无双和秘籍"},
  {"Musou Button", "Tombol Musou", "無双ボタン", "无双键"},
  {"One Hit", "Sekali Pukul", "一撃", "一击"},
  {"Original", "Asli", "原作", "原版"},
  {"New", "Baru", "新規", "新版"},

  {"Overhaul Mod", "Mod Overhaul", "Overhaul MOD", "Overhaul 模组"},
  {"New officers, PS2 battles, outfits and horses of the DW6 Overhaul mod.", "Perwira baru, pertempuran PS2, kostum, dan kuda dari mod DW6 Overhaul.", "DW6 Overhaul MODの新武将、PS2版の戦場、衣装、馬を使います。", "使用 DW6 Overhaul 模组的新武将、PS2 战场、服装和坐骑。"},
  {"Challenges", "Tantangan", "チャレンジ", "挑战"},
  {"Special goals in battle that earn mythic weapons and the horses of the kings.", "Target khusus di pertempuran, hadiahnya senjata mythic dan kuda para raja.", "戦場の特別な目標を達成すると、神器と王の馬が手に入ります。", "完成战场上的特殊目标，可获得神话武器和君主坐骑。"},
  {"Movies", "Movie", "ムービー", "动画"},
  {"Off skips every movie.", "Mati berarti semua movie dilewati.", "オフにするとすべてのムービーを飛ばします。", "关闭后跳过所有动画。"},
  {"60 fps Movies", "Movie 60 fps", "60 fpsムービー", "60 fps 动画"},
  {"The smoother movies of the mod, when they are in mods/movie.", "Movie yang lebih halus dari mod, jika ada di mods/movie.", "mods/movieにあるMODの滑らかなムービーを使います。", "使用 mods/movie 中模组的流畅动画。"},
  {"Movie Sharpness", "Ketajaman Movie", "ムービーの鮮明さ", "动画锐化"},
  {"Makes the movies crisper without halos around the edges.", "Movie lebih tajam tanpa garis putih di tepi gambar.", "輪郭をにじませずにムービーをくっきり見せます。", "让动画更清晰，边缘不会出现光晕。"},
  {"Rumble", "Getaran", "振動", "震动"},
  {"Strength of the vibration.", "Kekuatan getaran kontroler.", "振動の強さです。", "震动的强度。"},
  {"Invert Camera X", "Balik Kamera X", "カメラ左右反転", "镜头左右反转"},
  {"Turns the camera the other way when the stick goes left or right.", "Arah kamera dibalik saat stik digerakkan ke kiri atau kanan.", "スティックを左右に倒したときの向きを逆にします。", "左右推动摇杆时，镜头反向转动。"},
  {"Invert Camera Y", "Balik Kamera Y", "カメラ上下反転", "镜头上下反转"},
  {"Turns the camera the other way when the stick goes up or down.", "Arah kamera dibalik saat stik digerakkan ke atas atau bawah.", "スティックを上下に倒したときの向きを逆にします。", "上下推动摇杆时，镜头反向转动。"},
  {"Button Icons", "Ikon Tombol", "ボタン表示", "按键图标"},
  {"Buttons shown in the menus of the game. Use the ones on your controller.", "Gambar tombol di menu game. Pilih yang sesuai dengan kontroler Anda.", "ゲームのメニューに表示するボタンです。お使いのコントローラーに合わせてください。", "游戏菜单中显示的按键，请选择与手柄相符的一种。"},
  {"Show FPS", "Tampilkan FPS", "FPS表示", "显示 FPS"},
  {"Frame rate and frame times in the corner.", "Frame rate dan waktu per frame di pojok layar.", "画面の隅にフレームレートと処理時間を表示します。", "在屏幕角落显示帧率和每帧时间。"},

  {"Resolution", "Resolusi", "解像度", "分辨率"},
  {"1080p is for the dock and costs much more GPU time.", "1080p untuk mode dock dan jauh lebih berat bagi GPU.", "1080pはTVモード用で、GPUの負荷が大きく増えます。", "1080p 适合底座模式，GPU 负担会大幅增加。"},
  {"Dynamic Resolution", "Resolusi Dinamis", "動的解像度", "动态分辨率"},
  {"Draws the battle a little smaller while the GPU cannot keep up with 60 fps.", "Pertempuran digambar sedikit lebih kecil saat GPU tidak sanggup 60 fps.", "GPUが60 fpsに届かない間だけ、戦場を少し低い解像度で描きます。", "GPU 达不到 60 fps 时，略微降低战场的分辨率。"},
  {"Anti-Aliasing Quality", "Kualitas Anti-Aliasing", "アンチエイリアス品質", "抗锯齿质量"},
  {"For Anti-Aliasing in the game's own options. Not used while Edge Smoothing is on.", "Untuk Anti-Aliasing di opsi game. Tidak dipakai selama Penghalus Tepi menyala.", "ゲーム内オプションのアンチエイリアス用です。輪郭の補正がオンの間は使いません。", "用于游戏选项中的抗锯齿。开启边缘平滑时不使用。"},
  {"Edge Smoothing", "Penghalus Tepi", "輪郭の補正", "边缘平滑"},
  {"Smooths jagged edges after drawing. FXAA is light, SMAA is sharper. Takes the place of Anti-Aliasing, which costs more.", "Menghaluskan tepi bergerigi setelah digambar. FXAA ringan, SMAA lebih tajam. Menggantikan Anti-Aliasing yang lebih berat.", "描画後に輪郭のギザギザをなめらかにします。FXAAは軽く、SMAAはより鮮明です。重いアンチエイリアスの代わりになります。", "绘制后平滑锯齿边缘。FXAA 较轻，SMAA 更清晰。代替负担更大的抗锯齿。"},
  {"Draw Distance", "Jarak Pandang", "描画距離", "绘制距离"},
  {"Buildings, trees and ground stay detailed further away. One player. Costs CPU and GPU time.", "Bangunan, pohon, dan tanah tetap detail dari jauh. Satu pemain. Membebani CPU dan GPU.", "遠くの建物、木、地面も細かく描きます。1人プレイ用。CPUとGPUの負荷が増えます。", "远处的建筑、树木和地面保持细节。仅限单人，会增加 CPU 和 GPU 负担。"},
  {"Soldier Detail", "Detail Prajurit", "兵士の精細さ", "士兵细节"},
  {"Soldiers keep their fine model and appear further away. One player. Costs CPU and GPU time.", "Prajurit tetap detail dan terlihat dari lebih jauh. Satu pemain. Membebani CPU dan GPU.", "兵士を細かいモデルのまま、より遠くまで表示します。1人プレイ用。CPUとGPUの負荷が増えます。", "士兵保持精细模型，并在更远处显示。仅限单人，会增加 CPU 和 GPU 负担。"},
  {"Fog Distance", "Jarak Kabut", "霧の距離", "雾气距离"},
  {"Moves the end of the fog, so you see further into the battlefield.", "Batas kabut dijauhkan, jadi medan perang terlihat lebih jauh.", "霧の終わりを遠ざけ、戦場をより遠くまで見渡せます。", "将雾气边界推远，可以看到更远的战场。"},
  {"Shadow Sharpness", "Ketajaman Bayangan", "影の鮮明さ", "阴影清晰度"},
  {"Finer edges of the shadows. Costs GPU time.", "Tepi bayangan lebih halus. Membebani GPU.", "影の輪郭が細かくなります。GPUの負荷が増えます。", "阴影边缘更精细，会增加 GPU 负担。"},
  {"Steady Shadows", "Bayangan Stabil", "影の安定化", "稳定阴影"},
  {"The edges of the shadows no longer flicker while the camera moves.", "Tepi bayangan tidak lagi berkedip saat kamera bergerak.", "カメラを動かしても影の輪郭がちらつかなくなります。", "移动镜头时，阴影边缘不再闪烁。"},
  {"Camera View", "Sudut Pandang Kamera", "カメラの視野", "镜头视野"},
  {"How much of the battle the camera shows. A wider view draws more.", "Seberapa luas pertempuran terlihat. Makin lebar, makin banyak yang digambar.", "カメラに映る範囲です。広いほど描画量が増えます。", "镜头显示的范围。视野越宽，绘制的内容越多。"},

  {"Renbu Aura", "Aura Renbu", "連舞オーラ", "连舞光环"},
  {"The glow around your officer at Renbu rank 1 to 3.", "Cahaya di sekitar perwira Anda pada tingkat Renbu 1 sampai 3.", "連舞ランク1から3のとき、武将の周りに出る光です。", "连舞等级 1 到 3 时，武将周围的光芒。"},
  {"Evolved Aura", "Aura Evolusi", "覚醒オーラ", "觉醒光环"},
  {"Around officers in their evolved outfit, and Orochi. Flames cost some GPU time.", "Di sekitar perwira berkostum evolusi dan Orochi. Aura api sedikit membebani GPU.", "覚醒衣装の武将とオロチの周りに出ます。炎はGPUの負荷が少し増えます。", "出现在觉醒服装的武将和大蛇周围。火焰会略微增加 GPU 负担。"},
  {"Change Form", "Berubah Wujud", "変身", "变身"},
  {"Your officer turns into the evolved outfit. Musou Button: the first press with a full gauge.", "Perwira berubah ke kostum evolusi. Tombol Musou: tekanan pertama saat gauge penuh.", "武将が覚醒衣装に変わります。無双ボタン：ゲージ満タンで最初に押したとき。", "武将变为觉醒服装。无双键：槽满后第一次按下时。"},
  {"Full Musou Glow", "Cahaya Musou Penuh", "無双満タンの光", "无双满槽光芒"},
  {"A blue glow while the Musou gauge is full.", "Cahaya biru selama gauge Musou penuh.", "無双ゲージが満タンの間、青く光ります。", "无双槽全满时发出蓝光。"},
  {"Tome Aura", "Aura Kitab", "秘伝書オーラ", "秘籍光环"},
  {"A red glow while a Tome is active.", "Cahaya merah selama kitab aktif.", "秘伝書の効果中、赤く光ります。", "秘籍生效时发出红光。"},
  {"Hold Renbu Rank", "Tahan Tingkat Renbu", "連舞ランク維持", "保持连舞等级"},
  {"The Renbu gauge stays at the highest rank your officer has.", "Gauge Renbu tetap di tingkat tertinggi milik perwira Anda.", "連舞ゲージを武将の最高ランクのまま保ちます。", "连舞槽保持在武将的最高等级。"},

  {"All Officers", "Semua Perwira", "全武将", "所有武将"},
  {"Weapons and moves of Dynasty Warriors 8. They change when the game starts.", "Senjata dan jurus dari Dynasty Warriors 8. Berganti saat game dimulai.", "真・三國無双7の武器と技です。ゲーム開始時に切り替わります。", "真・三国无双 7 的武器和招式，在游戏启动时切换。"},
  {"Another weapon with its own moves, from Dynasty Warriors 8.", "Senjata lain dengan jurusnya sendiri, dari Dynasty Warriors 8.", "真・三國無双7の、専用の技を持つ別の武器です。", "来自真・三国无双 7 的另一种武器，有自己的招式。"},
  {"Lu Bu", "Lu Bu", "呂布", "吕布"}, {"Guan Ping", "Guan Ping", "関平", "关平"}, {"Wei Yan", "Wei Yan", "魏延", "魏延"}, {"Xiahou Dun", "Xiahou Dun", "夏侯惇", "夏侯惇"},
  {"Dian Wei", "Dian Wei", "典韋", "典韦"}, {"Lu Xun", "Lu Xun", "陸遜", "陆逊"}, {"Sun Ce", "Sun Ce", "孫策", "孙策"}, {"Huang Zhong", "Huang Zhong", "黄忠", "黄忠"},
  {"Xiahou Yuan", "Xiahou Yuan", "夏侯淵", "夏侯渊"}, {"Dong Zhuo", "Dong Zhuo", "董卓", "董卓"}, {"Sun Shang Xiang", "Sun Shang Xiang", "孫尚香", "孙尚香"}, {"Taishi Ci", "Taishi Ci", "太史慈", "太史慈"},
  {"Ling Tong", "Ling Tong", "凌統", "凌统"}, {"Zhen Ji", "Zhen Ji", "甄姫", "甄姬"}, {"Zhou Tai", "Zhou Tai", "周泰", "周泰"}, {"Da Qiao", "Da Qiao", "大喬", "大乔"}, {"Meng Huo", "Meng Huo", "孟獲", "孟获"},
  {"Halberd", "Tombak Kapak", "戟", "戟"}, {"Great Sword", "Pedang Besar", "大剣", "大剑"}, {"Double Voulge", "Voulge Ganda", "双刃刀", "双刃刀"}, {"Podao", "Podao", "朴刀", "朴刀"},
  {"Axe", "Kapak", "斧", "斧"}, {"Twin Swords", "Pedang Kembar", "双剣", "双剑"}, {"Tonfas", "Tonfa", "旋棍", "旋棍"}, {"Bow", "Busur", "弓", "弓"},
  {"Bow and Rod", "Busur dan Tongkat", "弓と棍", "弓与棍"}, {"Bombs", "Bom", "爆弾", "炸弹"}, {"Wheels", "Cakram", "圏", "圈"}, {"Twin Rods", "Tongkat Kembar", "双鞭", "双鞭"},
  {"Nunchaku", "Nunchaku", "両節棍", "双节棍"}, {"Flute", "Suling", "笛", "笛"}, {"Curved Sword", "Pedang Lengkung", "弧刀", "弧刀"}, {"Staff", "Tongkat", "杖", "杖"}, {"Gauntlets", "Sarung Tangan Besi", "手甲", "铁手套"}, {"Not installed", "Belum terpasang", "未導入", "未安装"},
  {"The files of this weapon are not in mods/movesets. The DW6 Overhaul installer makes them from Dynasty Warriors 8.", "File senjata ini belum ada di mods/movesets. Penginstal DW6 Overhaul membuatnya dari Dynasty Warriors 8.", "この武器のファイルが mods/movesets にありません。DW6 Overhaul のインストーラーが真・三國無双7から作成します。", "mods/movesets 中没有这把武器的文件。DW6 Overhaul 安装程序会从真・三国无双 7 生成。"},
  {"Experimental in the mod: he sometimes jumps from place to place and many blows miss.", "Masih percobaan di mod-nya: dia kadang melompat tempat dan banyak pukulan meleset.", "MODでは実験段階です。瞬間移動したり、攻撃が外れることがあります。", "模组中的实验内容：他有时会瞬移，许多攻击会落空。"},

  {"Full Health", "Darah Penuh", "体力満タン", "体力全满"},
  {"The life of the players stays full.", "Darah pemain selalu penuh.", "プレイヤーの体力が減りません。", "玩家的体力始终全满。"},
  {"Full Musou", "Musou Penuh", "無双満タン", "无双全满"},
  {"The Musou gauge is full again after every attack.", "Gauge Musou langsung penuh lagi setelah setiap serangan.", "攻撃のたびに無双ゲージが満タンに戻ります。", "每次攻击后，无双槽重新充满。"},
  {"Full Renbu", "Renbu Penuh", "連舞満タン", "连舞全满"},
  {"The Renbu gauge stays full.", "Gauge Renbu selalu penuh.", "連舞ゲージが減りません。", "连舞槽始终全满。"},
  {"Attack Power", "Kekuatan Serangan", "攻撃力", "攻击力"},
  {"Damage that the players deal.", "Kerusakan dari serangan pemain.", "プレイヤーが与えるダメージです。", "玩家造成的伤害。"},
  {"No Time Limit", "Tanpa Batas Waktu", "時間制限なし", "无时间限制"},
  {"The 90 minutes of a battle do not run out.", "Waktu 90 menit di pertempuran tidak akan habis.", "戦闘の制限時間90分がなくなりません。", "战斗的 90 分钟时限不会用完。"},
  {"Always Get the Best Horse", "Selalu dapat kuda terbaik", "常に最高の馬を入手", "总是获得最佳战马"},
  {"Every horse won after a battle has a heavenly physique and eyes that consider the world.", "Setiap kuda yang didapat setelah pertarungan berstatus terbaik (heavenly physique).", "戦闘後に手に入る馬が、すべて最高の素質になります。", "战斗后获得的每匹战马都拥有最佳资质。"},
  {"Always Get the Best Weapon", "Selalu dapat senjata terbaik", "常に最高の武器を入手", "总是获得最佳武器"},
  {"Every weapon won after a battle has attack 100 and four abilities.", "Setiap senjata yang didapat setelah menang punya power 100 dan 4 ability.", "戦闘後に手に入る武器が、すべて攻撃力100・特性4つになります。", "战斗后获得的每把武器攻击力为 100，并带有四个特性。"},
  {"Unlock All Officers", "Buka Semua Perwira", "全武将解放", "解锁所有武将"},
  {"Officers stay unlocked in your save, also when this is off again.", "Perwira tetap terbuka di save Anda, walau opsi ini dimatikan lagi.", "オフに戻しても、セーブデータでは解放されたままです。", "即使再次关闭，存档中的武将仍保持解锁。"},
  {"Language of these menus. The game itself stays in English.", "Bahasa untuk menu ini. Teks di dalam game tetap bahasa Inggris.", "このメニューの言語です。ゲーム本編は英語のままです。", "此菜单的语言。游戏本身仍为英文。"},

  {"From the next battle.", "Berlaku mulai pertempuran berikutnya.", "次の戦闘から有効になります。", "从下一场战斗开始生效。"},
  {"L / R  Page      Up / Down  Select      Left / Right  Change      B  Back", "L / R  Halaman      Atas / Bawah  Pilih      Kiri / Kanan  Ubah      B  Kembali", "L / R  ページ      上 / 下  選択      左 / 右  変更      B  戻る", "L / R  翻页      上 / 下  选择      左 / 右  更改      B  返回"},
  {"Up / Down  Select      Left / Right  Change      B  Back", "Atas / Bawah  Pilih      Kiri / Kanan  Ubah      B  Kembali", "上 / 下  選択      左 / 右  変更      B  戻る", "上 / 下  选择      左 / 右  更改      B  返回"},
  {"Up / Down  Select      A  Open      B  Close", "Atas / Bawah  Pilih      A  Buka      B  Tutup", "上 / 下  選択      A  開く      B  閉じる", "上 / 下  选择      A  打开      B  关闭"},
  {"Smoother edges, shadows, view distance and camera.", "Penghalus tepi, bayangan, jarak pandang, dan kamera.", "輪郭、影、描画距離、カメラの設定です。", "边缘、阴影、绘制距离和镜头。"},
  {"Glows around officers and the change into the evolved outfit.", "Cahaya di sekitar perwira dan perubahan ke kostum evolusi.", "武将の周りの光と覚醒衣装への変身です。", "武将周围的光芒，以及变为觉醒服装。"},
  {"Makes battles easier for the players.", "Bantuan untuk pemain di pertempuran.", "プレイヤーを有利にする設定です。", "为玩家提供帮助的设置。"},
  {"Assign controllers to the players.", "Atur kontroler untuk tiap pemain.", "プレイヤーにコントローラーを割り当てます。", "为玩家分配手柄。"},

  {"B  Back", "B  Kembali", "B  戻る", "B  返回"},
  {"A  Close", "A  Tutup", "A  閉じる", "A  关闭"},
  {"A  Download and Install      B  Back", "A  Unduh dan Pasang      B  Kembali", "A  ダウンロードして更新      B  戻る", "A  下载并安装      B  返回"},
  {"A  Try Again      B  Back", "A  Coba Lagi      B  Kembali", "A  もう一度      B  戻る", "A  重试      B  返回"},
  {"Installing the update ...\nDo not switch the console off.", "Memasang pembaruan ...\nJangan matikan konsol.", "アップデートを適用しています ...\n本体の電源を切らないでください。", "正在安装更新 ...\n请勿关闭主机电源。"},
  {"The update is installed.\nThe game closes now. Open it again to use it.", "Pembaruan sudah terpasang.\nGame akan ditutup. Buka lagi untuk memakainya.", "アップデートが完了しました。\nゲームを終了します。もう一度起動してください。", "更新已安装。\n游戏即将关闭，请重新打开。"},
  {"The new file could not be put in place.\nThe installed version was kept. Details are in dw6-nx.log.", "File baru tidak bisa dipasang.\nVersi lama tetap dipakai. Rinciannya ada di dw6-nx.log.", "新しいファイルを配置できませんでした。\n元のバージョンのままです。詳細はdw6-nx.logにあります。", "无法放置新文件。\n已保留原版本，详情见 dw6-nx.log。"},
  {"Looking for a new version ...", "Mencari versi baru ...", "新しいバージョンを確認しています ...", "正在检查新版本 ..."},
  {"This is the newest version.", "Ini versi terbaru.", "最新バージョンです。", "已是最新版本。"},
  {"Installed", "Terpasang", "現在", "当前版本"}, {"Available", "Tersedia", "最新", "可用版本"}, {"newer build", "build lebih baru", "新しいビルド", "较新的构建"}, {"Downloading", "Mengunduh", "ダウンロード中", "正在下载"},
  {"Out of memory.", "Memori tidak cukup.", "メモリが足りません。", "内存不足。"},
  {"The SD card cannot be written.", "Kartu SD tidak bisa ditulis.", "SDカードに書き込めません。", "无法写入 SD 卡。"},
  {"The download is damaged. Please try again.", "Unduhan rusak. Silakan coba lagi.", "ダウンロードしたファイルが壊れています。もう一度お試しください。", "下载的文件已损坏，请重试。"},
  {"GitHub answered with error #.", "GitHub menjawab dengan error #.", "GitHubからエラー#が返りました。", "GitHub 返回错误 #。"},
  {"GitHub answered with error #.\nPlease try again later.", "GitHub menjawab dengan error #.\nSilakan coba lagi nanti.", "GitHubからエラー#が返りました。\n後でもう一度お試しください。", "GitHub 返回错误 #。\n请稍后再试。"},
  {"No release can be seen. The GitHub repository is private:\nmake a token that may only read it, and put it into\nswitch/dw6-nx/github_token.txt on the SD card.", "Rilis tidak terlihat. Repositori GitHub ini privat:\nbuat token yang hanya boleh membaca, lalu simpan di\nswitch/dw6-nx/github_token.txt di kartu SD.", "リリースが見つかりません。GitHubのリポジトリは非公開です。\n読み取り専用のトークンを作り、SDカードの\nswitch/dw6-nx/github_token.txtに保存してください。", "看不到任何发布版本。GitHub 仓库是私有的：\n请创建只读令牌，并保存到 SD 卡的\nswitch/dw6-nx/github_token.txt。"},
  {"GitHub does not accept the token in github_token.txt\nfor this repository, or there is no release yet.", "GitHub menolak token di github_token.txt untuk\nrepositori ini, atau rilisnya belum ada.", "github_token.txtのトークンがこのリポジトリで使えないか、\nまだリリースがありません。", "GitHub 不接受 github_token.txt 中的令牌，\n或者还没有发布版本。"},
  // >>> challenges (tools/challenges_gen.py)
  {"Cao Cao", "Cao Cao", "曹操", "曹操"},
  {"Cao Hong", "Cao Hong", "曹洪", "曹洪"},
  {"Cao Pi", "Cao Pi", "曹丕", "曹丕"},
  {"Cao Ren", "Cao Ren", "曹仁", "曹仁"},
  {"Cao Xing", "Cao Xing", "曹性", "曹性"},
  {"Chen Wu", "Chen Wu", "陳武", "陈武"},
  {"Chunyu Qiong", "Chunyu Qiong", "淳于瓊", "淳于琼"},
  {"Da Ji", "Da Ji", "妲己", "妲己"},
  {"Da Qiao", "Da Qiao", "大喬", "大乔"},
  {"Deng Ai", "Deng Ai", "鄧艾", "邓艾"},
  {"Dian Wei", "Dian Wei", "典韋", "典韦"},
  {"Diao Chan", "Diao Chan", "貂蝉", "貂蝉"},
  {"Dong Zhuo", "Dong Zhuo", "董卓", "董卓"},
  {"Gan Ning", "Gan Ning", "甘寧", "甘宁"},
  {"Gao Shun", "Gao Shun", "高順", "高顺"},
  {"Guan Ping", "Guan Ping", "関平", "关平"},
  {"Guan Yu", "Guan Yu", "関羽", "关羽"},
  {"Guo Huai", "Guo Huai", "郭淮", "郭淮"},
  {"Han Hao", "Han Hao", "韓浩", "韩浩"},
  {"Han Meng", "Han Meng", "韓猛", "韩猛"},
  {"Huang Gai", "Huang Gai", "黄蓋", "黄盖"},
  {"Huang Zhong", "Huang Zhong", "黄忠", "黄忠"},
  {"Jiang Wei", "Jiang Wei", "姜維", "姜维"},
  {"Keiji", "Keiji", "慶次", "庆次"},
  {"Kiyomori", "Kiyomori", "清盛", "清盛"},
  {"Li Jue", "Li Jue", "李傕", "李傕"},
  {"Ling Tong", "Ling Tong", "凌統", "凌统"},
  {"Liu Bei", "Liu Bei", "劉備", "刘备"},
  {"Liu Xun", "Liu Xun", "劉勲", "刘勋"},
  {"Lu Bu", "Lu Bu", "呂布", "吕布"},
  {"Lu Meng", "Lu Meng", "呂蒙", "吕蒙"},
  {"Lu Xun", "Lu Xun", "陸遜", "陆逊"},
  {"Ma Chao", "Ma Chao", "馬超", "马超"},
  {"Ma Su", "Ma Su", "馬謖", "马谡"},
  {"Meng Huo", "Meng Huo", "孟獲", "孟获"},
  {"Orochi", "Orochi", "遠呂智", "远吕智"},
  {"Orochi X", "Orochi X", "遠呂智X", "远吕智X"},
  {"Pang Tong", "Pang Tong", "龐統", "庞统"},
  {"Sima Yi", "Sima Yi", "司馬懿", "司马懿"},
  {"Sun Ce", "Sun Ce", "孫策", "孙策"},
  {"Sun Jian", "Sun Jian", "孫堅", "孙坚"},
  {"Sun Quan", "Sun Quan", "孫権", "孙权"},
  {"Sun Shang Xiang", "Sun Shang Xiang", "孫尚香", "孙尚香"},
  {"Sun Wukong", "Sun Wukong", "孫悟空", "孙悟空"},
  {"Tadakatsu", "Tadakatsu", "忠勝", "忠胜"},
  {"Taishi Ci", "Taishi Ci", "太史慈", "太史慈"},
  {"Wei Yan", "Wei Yan", "魏延", "魏延"},
  {"Xiahou Dun", "Xiahou Dun", "夏侯惇", "夏侯惇"},
  {"Xiahou Yuan", "Xiahou Yuan", "夏侯淵", "夏侯渊"},
  {"Xiao Qiao", "Xiao Qiao", "小喬", "小乔"},
  {"Xu Huang", "Xu Huang", "徐晃", "徐晃"},
  {"Xu Rong", "Xu Rong", "徐栄", "徐荣"},
  {"Xu Zhu", "Xu Zhu", "許褚", "许褚"},
  {"Yan Baihu", "Yan Baihu", "厳白虎", "严白虎"},
  {"Yuan Shao", "Yuan Shao", "袁紹", "袁绍"},
  {"Yue Ying", "Yue Ying", "月英", "月英"},
  {"Zhang Fei", "Zhang Fei", "張飛", "张飞"},
  {"Zhang He", "Zhang He", "張郃", "张郃"},
  {"Zhang Jiao", "Zhang Jiao", "張角", "张角"},
  {"Zhang Liang", "Zhang Liang", "張梁", "张梁"},
  {"Zhang Liao", "Zhang Liao", "張遼", "张辽"},
  {"Zhang Ren", "Zhang Ren", "張任", "张任"},
  {"Zhao Yun", "Zhao Yun", "趙雲", "赵云"},
  {"Zhen Ji", "Zhen Ji", "甄姫", "甄姬"},
  {"Zhong Hui", "Zhong Hui", "鍾会", "钟会"},
  {"Zhou Tai", "Zhou Tai", "周泰", "周泰"},
  {"Zhou Yu", "Zhou Yu", "周瑜", "周瑜"},
  {"Zhuge Liang", "Zhuge Liang", "諸葛亮", "诸葛亮"},
  {"Cheng Du", "Cheng Du", "成都", "成都"},
  {"Chi Bi", "Chi Bi", "赤壁", "赤壁"},
  {"Conquest of Wu", "Penaklukan Wu", "江東制圧", "征伐江东"},
  {"Fan Castle", "Kastil Fan", "樊城", "樊城"},
  {"Guan Du", "Guan Du", "官渡", "官渡"},
  {"Han Zhong", "Han Zhong", "漢中", "汉中"},
  {"He Fei Castle", "Kastil He Fei", "合肥新城", "合肥新城"},
  {"He Fei", "He Fei", "合肥", "合肥"},
  {"Hu Lao Gate", "Gerbang Hu Lao", "虎牢関", "虎牢关"},
  {"Jiang Dong", "Jiang Dong", "江東", "江东"},
  {"Jie Ting", "Jie Ting", "街亭", "街亭"},
  {"Jing Province", "Provinsi Jing", "荊州", "荆州"},
  {"Mt. Ding Jun", "Gunung Ding Jun", "定軍山", "定军山"},
  {"Ru Xu Kou", "Ru Xu Kou", "濡須口", "濡须口"},
  {"Shi Ting", "Shi Ting", "石亭", "石亭"},
  {"Tong Gate", "Gerbang Tong", "潼関", "潼关"},
  {"Wu Zhang Plains", "Dataran Wu Zhang", "五丈原", "五丈原"},
  {"Xia Pi", "Xia Pi", "下邳", "下邳"},
  {"Xu Chang", "Xu Chang", "許昌", "许昌"},
  {"Yellow Turbans", "Turban Kuning", "黄巾の乱", "黄巾之乱"},
  {"Yi Ling", "Yi Ling", "夷陵", "夷陵"},
  {"Allied", "Sekutu", "連合軍", "联军"},
  {"Wei", "Wei", "魏", "魏"},
  {"Wu", "Wu", "呉", "吴"},
  {"Shu", "Shu", "蜀", "蜀"},
  {"True Red Hare", "Red Hare Sejati", "真・赤兎馬", "真·赤兔马"},
  {"True Hex Mark", "Hex Mark Sejati", "真・的盧", "真·的卢"},
  {"True Shadow Runner", "Shadow Runner Sejati", "真・絶影", "真·绝影"},
  {"True Ebon", "Ebon Sejati", "真・黒王", "真·黑王"},
  {"True Dapple", "Dapple Sejati", "真・連銭葦毛", "真·花斑马"},
  {"True Auburn", "Auburn Sejati", "真・栗毛", "真·栗色马"},
  {"True Frost", "Frost Sejati", "真・霜王", "真·霜王"},
  {"Demonic Red Hare", "Red Hare Iblis", "魔・赤兎馬", "魔·赤兔马"},
  {"Matsukaze", "Matsukaze", "松風", "松风"},
  {"Mythic weapon of this officer. Master: attack 120, Chaos: attack 150.", "Senjata mitos perwira ini. Master: serangan 120, Chaos: serangan 150.", "この武将の神話の武器。マスター: 攻撃120、カオス: 攻撃150。", "该武将的神话武器。大师难度：攻击120，混沌难度：攻击150。"},
  {"True king horse. Master: 550 in every stat, Chaos: 600.", "Kuda raja sejati. Master: 550 di semua status, Chaos: 600.", "真の名馬。マスター: 全能力550、カオス: 600。", "真·名马。大师难度：全属性550，混沌难度：600。"},
  {"Play as {a} in {b}, on Master or Chaos.", "Mainkan {a} di {b}, dalam kesulitan Master atau Chaos.", "{a}で{b}をマスターまたはカオスでプレイ。", "使用{a}，在{b}以大师或混沌难度游玩。"},
  {"Defeat {n} enemies", "Kalahkan {n} musuh", "敵を{n}人撃破", "击败{n}名敌人"},
  {"win within {n} minutes", "menang dalam {n} menit", "{n}分以内に勝利", "在{n}分钟内获胜"},
  {"clear all three targets", "capai ketiga target", "三つの目標をすべて達成", "达成全部三个目标"},
  {"keep your life above {n}%", "jaga nyawa di atas {n}%", "体力を{n}%以上に保つ", "生命值保持在{n}%以上"},
  {"To win it: {a}.", "Syaratnya: {a}.", "条件: {a}。", "条件：{a}。"},
  {"Also defeat {a} yourself, with your own last hit.", "Kalahkan juga {a} sendiri, dengan serangan terakhirmu.", "さらに{a}を自分のとどめで倒す。", "另外须亲手（最后一击）击败{a}。"},
  {"After they have come back, defeat all of them yourself.", "Setelah mereka kembali, kalahkan semuanya sendiri.", "復活した後、全員を自分で倒す。", "在他们复活后，亲手全部击败。"},
  {".", ".", "。", "。"},
  {"# K.O.s.", "# K.O.", "撃破数#。", "击破数#。"},
  {"Win within # minutes.", "Menang dalam # menit.", "#分以内に勝利。", "在#分钟内获胜。"},
  {"All three targets.", "Ketiga target tercapai.", "三つの目標すべて達成。", "达成全部三个目标。"},
  {"Life never below #%.", "Nyawa tidak pernah di bawah #%.", "体力が常に#%以上。", "生命值始终不低于#%。"},
  {"Defeat yourself:", "Kalahkan sendiri:", "自分で倒す:", "亲手击败:"},
  {"Defeat all of them yourself after they have come back:", "Kalahkan semuanya sendiri setelah mereka kembali:", "復活した後に全員を自分で倒す:", "在他们复活后亲手全部击败:"},
  {"First all five must fall once, to anybody, before you go near Cao Cao", "Lima orang itu harus tumbang sekali dulu oleh siapa pun, sebelum mendekati Cao Cao", "先に五人全員を誰かが一度倒し、曹操に近づかないこと", "须先由任何人各击败五人一次，且不要靠近曹操"},
  {", ", ", ", "、", "、"},
  {"Challenges", "Tantangan", "チャレンジ", "挑战"},
  {"Mythic Weapon", "Senjata Mitos", "神話の武器", "神话武器"},
  {"Special goals in battle that earn mythic weapons and the horses of the kings. Each row tells how to win one.", "Tujuan khusus dalam pertempuran yang memberi senjata mitos dan kuda raja. Tiap baris menjelaskan caranya.", "神話の武器や名馬が手に入る戦場の特別な目標。各行に入手方法が書かれています。", "战斗中的特殊目标，可获得神话武器和名马。每一行说明获得方法。"},
  {"Unlock All Stages", "Buka Semua Stage", "全ステージ解放", "解锁全部关卡"},
  {"Every battle of Free Mode stays unlocked in your save, also when this is off again.", "Semua pertempuran Free Mode tetap terbuka di save-mu, juga saat ini dimatikan lagi.", "フリーモードの全ての戦場がセーブに残ります。オフにしても解放されたままです。", "自由模式的全部战场会保留在存档中，之后关闭此项也不会锁回。"},
  // <<< challenges
};
const Text* find(const std::string& s) { static const std::unordered_map<std::string, const Text*> m = [] { std::unordered_map<std::string, const Text*> t; for (auto& x : kTexts) t[x.en] = &x; return t; }(); auto i = m.find(s); return i == m.end() ? nullptr : i->second; }
int language() { static u32 seen = ~0u; static int now = 0; if (u32 r = config_revision(); r != seen) { seen = r; now = std::clamp(config_int("language"), 0, 3); } return now; }

struct Glyph { i16 x, y, w, h, l, t, adv; };
struct Sheet { int w = 0; std::vector<u8> px; std::unordered_map<u32, Glyph> g[3]; } g_sheets[3];   // Latin, Japanese, Chinese
bool load(Sheet& s, const std::string& name) {
  std::vector<u32> px; int w, h; if (!image_load((name + ".png").c_str(), &w, &h, &px)) return false;
  s.w = w; s.px.resize(px.size()); for (size_t i = 0; i < px.size(); ++i) s.px[i] = (u8)px[i];
  FILE* f = fopen((plat_assets() + name + ".txt").c_str(), "r"); if (!f) return false;
  char l[96]; int font = -1; u32 next = 32; while (fgets(l, sizeof l, f)) {
    int v[8]; if (!strncmp(l, "font", 4)) { ++font; next = 32; continue; }
    int n = sscanf(l, "%d %d %d %d %d %d %d %d", v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6, v + 7); if (n < 7 || font < 0 || font > 2) continue;
    const int* p = n == 8 ? v + 1 : v; s.g[font][n == 8 ? (u32)v[0] : next++] = {(i16)p[0], (i16)p[1], (i16)p[2], (i16)p[3], (i16)p[4], (i16)p[5], (i16)p[6]};
  }
  fclose(f); return font == 2;
}
u32 next_char(const std::string& s, size_t* i) {   // UTF-8
  u8 c = (u8)s[(*i)++]; if (c < 0x80) return c;
  int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1; u32 v = c & (0x3F >> more); while (more-- && *i < s.size()) v = v << 6 | ((u8)s[(*i)++] & 0x3F); return v;
}
const Glyph* glyph(u32 c, int font, const Sheet** from) {
  static const int order[4][3] = {{0, 1, 2}, {0, 1, 2}, {0, 1, 2}, {0, 2, 1}};   // the same sign can look different in Japanese and Chinese
  for (int k : order[language()]) { auto i = g_sheets[k].g[font].find(c); if (i != g_sheets[k].g[font].end()) { *from = &g_sheets[k]; return &i->second; } }
  return nullptr;
}
}  // namespace

std::string tr(const std::string& s) {
  if (!s.empty() && s[0] == '\x01') return challenge_text(s);
  int l = language(); if (!l || s.empty()) return s;
  auto in = [&](const Text* t) { return std::string(l == 1 ? t->id : l == 2 ? t->ja : t->zh); }; if (const Text* t = find(s)) return in(t);
  size_t a = s.find_first_of("0123456789"), b = a == std::string::npos ? a : s.find_first_not_of("0123456789", a); if (a == std::string::npos) return s;
  std::string n = s.substr(a, b == std::string::npos ? b : b - a); const Text* t = find(s.substr(0, a) + "#" + (b == std::string::npos ? "" : s.substr(b))); if (!t) return s;
  std::string o = in(t); if (size_t k = o.find('#'); k != std::string::npos) o.replace(k, 1, n);
  return o;
}
bool letters_load() { static const bool ok = load(g_sheets[0], "font") && load(g_sheets[1], "font_ja") && load(g_sheets[2], "font_zh"); return ok; }
int letters_width(const std::string& s, int font) { int w = 0; const Sheet* o; for (size_t i = 0; i < s.size();) if (const Glyph* g = glyph(next_char(s, &i), font, &o)) w += g->adv; return w; }
u32 color_mix(u32 a, u32 b, float t) {
  u32 k = (u32)(std::clamp(t, 0.0f, 1.0f) * 256), r = 0xFF000000; for (u32 s = 0; s < 24; s += 8) r |= (((a >> s & 255) * (256 - k) + (b >> s & 255) * k) >> 8) << s;
  return r;
}
void letters_draw(const Canvas& c, int x, int y, const std::string& s, int font, u32 color, float a) {
  for (size_t k = 0; k < s.size();) {
    const Sheet* o; const Glyph* g = glyph(next_char(s, &k), font, &o); if (!g) continue;
    for (int j = 0; j < g->h; ++j) for (int i = 0; i < g->w; ++i) {
      int px = x + g->l + i, py = y + g->t + j; u32 v = o->px[(size_t)((g->y + j) * o->w + g->x + i)]; if (v && px >= 0 && px < c.w && py >= 0 && py < c.h) c.px[py * c.w + px] = color_mix(c.px[py * c.w + px], color, a * (float)v / 255);
    }
    x += g->adv;
  }
}
std::vector<std::string> letters_wrap(const std::string& s, int font, int width) {   // breaks at spaces, and between Japanese or Chinese signs
  std::vector<std::string> out; std::string line; size_t can = 0;
  for (size_t i = 0; i < s.size();) {
    size_t at = i; u32 c = next_char(s, &i); if (c == '\n') { out.push_back(line); line.clear(); can = 0; continue; }
    bool stay = c == 0x3001 || c == 0x3002 || c == 0xFF0C || c == 0xFF1A;   // no line starts with these
    if (c > 0x2E80 && !stay) can = line.size();
    line += s.substr(at, i - at); if (c == ' ') can = line.size();
    if (letters_width(line, font) > width && can) { out.push_back(line.substr(0, can)); line.erase(0, can); can = 0; }
  }
  if (!line.empty()) out.push_back(line);
  return out;
}
