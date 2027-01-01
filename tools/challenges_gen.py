"""Makes the Challenges tab of the Settings: reads the table of the DW6 Overhaul mod (third_party/DW6-Overhaul/src/game/challenge_table.inc, read only) and writes
runtime/src/challenge_rows.inc (one row per challenge) and, between two marks in runtime/src/lang.cpp, the names and sentences in the four languages.
Run tools/lang_fonts.py afterwards. Usage: python -I tools/challenges_gen.py"""
import re
T = open("third_party/DW6-Overhaul/src/game/challenge_table.inc", encoding="utf8").read()
HORSES = {1: "True Red Hare", 2: "True Hex Mark", 3: "True Shadow Runner", 4: "True Ebon", 5: "True Dapple", 6: "True Auburn", 7: "True Frost", 8: "Demonic Red Hare", 9: "Matsukaze"}
HORSE_TR = {"True Red Hare": ("Red Hare Sejati", "真・赤兎馬", "真·赤兔马"), "True Hex Mark": ("Hex Mark Sejati", "真・的盧", "真·的卢"),
  "True Shadow Runner": ("Shadow Runner Sejati", "真・絶影", "真·绝影"), "True Ebon": ("Ebon Sejati", "真・黒王", "真·黑王"),
  "True Dapple": ("Dapple Sejati", "真・連銭葦毛", "真·花斑马"), "True Auburn": ("Auburn Sejati", "真・栗毛", "真·栗色马"),
  "True Frost": ("Frost Sejati", "真・霜王", "真·霜王"), "Demonic Red Hare": ("Red Hare Iblis", "魔・赤兎馬", "魔·赤兔马"), "Matsukaze": ("Matsukaze", "松風", "松风"),
  "Mythic Weapon": ("Senjata Mitos", "神話の武器", "神话武器")}
O = {  # officer: (ja, zh)
 "Cao Cao": ("曹操", "曹操"), "Cao Hong": ("曹洪", "曹洪"), "Cao Pi": ("曹丕", "曹丕"), "Cao Ren": ("曹仁", "曹仁"), "Cao Xing": ("曹性", "曹性"), "Chen Wu": ("陳武", "陈武"),
 "Chunyu Qiong": ("淳于瓊", "淳于琼"), "Da Ji": ("妲己", "妲己"), "Da Qiao": ("大喬", "大乔"), "Deng Ai": ("鄧艾", "邓艾"), "Dian Wei": ("典韋", "典韦"), "Diao Chan": ("貂蝉", "貂蝉"),
 "Dong Zhuo": ("董卓", "董卓"), "Gan Ning": ("甘寧", "甘宁"), "Gao Shun": ("高順", "高顺"), "Guan Ping": ("関平", "关平"), "Guan Yu": ("関羽", "关羽"), "Guo Huai": ("郭淮", "郭淮"),
 "Han Hao": ("韓浩", "韩浩"), "Han Meng": ("韓猛", "韩猛"), "Huang Gai": ("黄蓋", "黄盖"), "Huang Zhong": ("黄忠", "黄忠"), "Jiang Wei": ("姜維", "姜维"), "Keiji": ("慶次", "庆次"),
 "Kiyomori": ("清盛", "清盛"), "Li Jue": ("李傕", "李傕"), "Ling Tong": ("凌統", "凌统"), "Liu Bei": ("劉備", "刘备"), "Liu Xun": ("劉勲", "刘勋"), "Lu Bu": ("呂布", "吕布"),
 "Lu Meng": ("呂蒙", "吕蒙"), "Lu Xun": ("陸遜", "陆逊"), "Ma Chao": ("馬超", "马超"), "Ma Su": ("馬謖", "马谡"), "Meng Huo": ("孟獲", "孟获"), "Orochi": ("遠呂智", "远吕智"),
 "Orochi X": ("遠呂智X", "远吕智X"), "Pang Tong": ("龐統", "庞统"), "Sima Yi": ("司馬懿", "司马懿"), "Sun Ce": ("孫策", "孙策"), "Sun Jian": ("孫堅", "孙坚"), "Sun Quan": ("孫権", "孙权"),
 "Sun Shang Xiang": ("孫尚香", "孙尚香"), "Sun Wukong": ("孫悟空", "孙悟空"), "Tadakatsu": ("忠勝", "忠胜"), "Taishi Ci": ("太史慈", "太史慈"), "Wei Yan": ("魏延", "魏延"),
 "Xiahou Dun": ("夏侯惇", "夏侯惇"), "Xiahou Yuan": ("夏侯淵", "夏侯渊"), "Xiao Qiao": ("小喬", "小乔"), "Xu Huang": ("徐晃", "徐晃"), "Xu Rong": ("徐栄", "徐荣"), "Xu Zhu": ("許褚", "许褚"),
 "Yan Baihu": ("厳白虎", "严白虎"), "Yuan Shao": ("袁紹", "袁绍"), "Yue Ying": ("月英", "月英"), "Zhang Fei": ("張飛", "张飞"), "Zhang He": ("張郃", "张郃"), "Zhang Jiao": ("張角", "张角"),
 "Zhang Liang": ("張梁", "张梁"), "Zhang Liao": ("張遼", "张辽"), "Zhang Ren": ("張任", "张任"), "Zhao Yun": ("趙雲", "赵云"), "Zhen Ji": ("甄姫", "甄姬"), "Zhong Hui": ("鍾会", "钟会"),
 "Zhou Tai": ("周泰", "周泰"), "Zhou Yu": ("周瑜", "周瑜"), "Zhuge Liang": ("諸葛亮", "诸葛亮")}
P = {  # place: (id, ja, zh)
 "Cheng Du": ("Cheng Du", "成都", "成都"), "Chi Bi": ("Chi Bi", "赤壁", "赤壁"), "Conquest of Wu": ("Penaklukan Wu", "江東制圧", "征伐江东"), "Fan Castle": ("Kastil Fan", "樊城", "樊城"),
 "Guan Du": ("Guan Du", "官渡", "官渡"), "Han Zhong": ("Han Zhong", "漢中", "汉中"), "He Fei Castle": ("Kastil He Fei", "合肥新城", "合肥新城"), "He Fei": ("He Fei", "合肥", "合肥"),
 "Hu Lao Gate": ("Gerbang Hu Lao", "虎牢関", "虎牢关"), "Jiang Dong": ("Jiang Dong", "江東", "江东"), "Jie Ting": ("Jie Ting", "街亭", "街亭"), "Jing Province": ("Provinsi Jing", "荊州", "荆州"),
 "Mt. Ding Jun": ("Gunung Ding Jun", "定軍山", "定军山"), "Ru Xu Kou": ("Ru Xu Kou", "濡須口", "濡须口"), "Shi Ting": ("Shi Ting", "石亭", "石亭"), "Tong Gate": ("Gerbang Tong", "潼関", "潼关"),
 "Wu Zhang Plains": ("Dataran Wu Zhang", "五丈原", "五丈原"), "Xia Pi": ("Xia Pi", "下邳", "下邳"), "Xu Chang": ("Xu Chang", "許昌", "许昌"), "Yellow Turbans": ("Turban Kuning", "黄巾の乱", "黄巾之乱"),
 "Yi Ling": ("Yi Ling", "夷陵", "夷陵")}
SIDE = {"Allied": ("Sekutu", "連合軍", "联军"), "Wei": ("Wei", "魏", "魏"), "Wu": ("Wu", "呉", "吴"), "Shu": ("Shu", "蜀", "蜀")}
F = [  # sentences: (en, id, ja, zh); # is the number
 ("Mythic weapon of this officer. Master: attack 120, Chaos: attack 150.", "Senjata mitos perwira ini. Master: serangan 120, Chaos: serangan 150.", "この武将の神話の武器。マスター: 攻撃120、カオス: 攻撃150。", "该武将的神话武器。大师难度：攻击120，混沌难度：攻击150。"),
 ("True king horse. Master: 550 in every stat, Chaos: 600.", "Kuda raja sejati. Master: 550 di semua status, Chaos: 600.", "真の名馬。マスター: 全能力550、カオス: 600。", "真·名马。大师难度：全属性550，混沌难度：600。"),
 ("Play as {a} in {b}, on Master or Chaos.", "Mainkan {a} di {b}, dalam kesulitan Master atau Chaos.", "{a}で{b}をマスターまたはカオスでプレイ。", "使用{a}，在{b}以大师或混沌难度游玩。"),
 ("Defeat {n} enemies", "Kalahkan {n} musuh", "敵を{n}人撃破", "击败{n}名敌人"), ("win within {n} minutes", "menang dalam {n} menit", "{n}分以内に勝利", "在{n}分钟内获胜"),
 ("clear all three targets", "capai ketiga target", "三つの目標をすべて達成", "达成全部三个目标"), ("keep your life above {n}%", "jaga nyawa di atas {n}%", "体力を{n}%以上に保つ", "生命值保持在{n}%以上"),
 ("To win it: {a}.", "Syaratnya: {a}.", "条件: {a}。", "条件：{a}。"), ("Also defeat {a} yourself, with your own last hit.", "Kalahkan juga {a} sendiri, dengan serangan terakhirmu.", "さらに{a}を自分のとどめで倒す。", "另外须亲手（最后一击）击败{a}。"),
 ("After they have come back, defeat all of them yourself.", "Setelah mereka kembali, kalahkan semuanya sendiri.", "復活した後、全員を自分で倒す。", "在他们复活后，亲手全部击败。"),
 (".", ".", "。", "。"),
 ("# K.O.s.", "# K.O.", "撃破数#。", "击破数#。"), ("Win within # minutes.", "Menang dalam # menit.", "#分以内に勝利。", "在#分钟内获胜。"), ("All three targets.", "Ketiga target tercapai.", "三つの目標すべて達成。", "达成全部三个目标。"),
 ("Life never below #%.", "Nyawa tidak pernah di bawah #%.", "体力が常に#%以上。", "生命值始终不低于#%。"), ("Defeat yourself:", "Kalahkan sendiri:", "自分で倒す:", "亲手击败:"),
 ("Defeat all of them yourself after they have come back:", "Kalahkan semuanya sendiri setelah mereka kembali:", "復活した後に全員を自分で倒す:", "在他们复活后亲手全部击败:"),
 ("First all five must fall once, to anybody, before you go near Cao Cao", "Lima orang itu harus tumbang sekali dulu oleh siapa pun, sebelum mendekati Cao Cao", "先に五人全員を誰かが一度倒し、曹操に近づかないこと", "须先由任何人各击败五人一次，且不要靠近曹操"),
 (", ", ", ", "、", "、"), ("Challenges", "Tantangan", "チャレンジ", "挑战"), ("Mythic Weapon", *HORSE_TR["Mythic Weapon"]),
 ("Special goals in battle that earn mythic weapons and the horses of the kings. Each row tells how to win one.", "Tujuan khusus dalam pertempuran yang memberi senjata mitos dan kuda raja. Tiap baris menjelaskan caranya.", "神話の武器や名馬が手に入る戦場の特別な目標。各行に入手方法が書かれています。", "战斗中的特殊目标，可获得神话武器和名马。每一行说明获得方法。"),
 ("Unlock All Stages", "Buka Semua Stage", "全ステージ解放", "解锁全部关卡"), ("Every battle of Free Mode stays unlocked in your save, also when this is off again.", "Semua pertempuran Free Mode tetap terbuka di save-mu, juga saat ini dimatikan lagi.", "フリーモードの全ての戦場がセーブに残ります。オフにしても解放されたままです。", "自由模式的全部战场会保留在存档中，之后关闭此项也不会锁回。"),
]
rows = []; rx = re.compile(r', \{(.*)\}, (\d+), (nullptr|"[^"]*"), "([^"]*)", "([^"]*)"\},$')
for line in T.splitlines():
    if not line.startswith("{"): continue
    h, off, sc, dif, kos, mins, tg, life = re.match(r"\{(\d+), (\d+), (\d+), (\d+), (\d+), (\d+), (true|false), (\d+)", line).groups()
    g = rx.search(line); riv = re.findall(r'\{"([^"]+)", \d+, \d+, (\d+)\}', g.group(1)); hint = None if g.group(3) == "nullptr" else g.group(3).strip('"'); name, stage = g.group(4), g.group(5)
    place, _, side = stage.partition(", "); assert name in O and place in P and (not side or side in SIDE or side in O), (name, stage)
    rows.append((int(h), name, place, side, int(kos), int(mins), tg == "true", int(life), [r[0] for r in riv], any(int(r[1]) for r in riv), hint))
    for r in riv: assert r[0] in O, r[0]
    if hint: assert any(f[0] == hint for f in F), hint
out = ["// Made by tools/challenges_gen.py from the table of the DW6 Overhaul mod: horse (0: the mythic weapon), officer, place, side, K.O.s, minutes, all targets, life %, officers to defeat, they came back, hint", "{"]
for h, n, p, s, k, m, t, l, r, a, hi in rows:
    q = lambda x: "nullptr" if x is None else '"%s"' % x
    out.append('  {%d, "%s", "%s", %s, %d, %d, %s, %d, {%s}, %s, %s},' % (h, n, p, q(s or None), k, m, "true" if t else "false", l, ", ".join('"%s"' % x for x in r), "true" if a else "false", q(hi)))
out.append("};"); open("runtime/src/challenge_rows.inc", "w", encoding="utf8", newline="\n").write("\n".join(out) + "\n")
texts = [(o, o, *v) for o, v in O.items()] + [(k, *v) for k, v in P.items()] + [(k, *v) for k, v in SIDE.items() if k != "Wei" or True] + [(k, *v) for k, v in HORSE_TR.items() if k != "Mythic Weapon"] + F
seen = set(); lines = []
for t in texts:
    if len(t) == 5 and t[0] == t[1] and t[0] in O: t = (t[0], t[0], t[2], t[3])      # officer names: Indonesian as English
    if len(t) == 4 and False: pass
    en = t[0]
    if en in seen: continue
    seen.add(en); lines.append('  {"%s", "%s", "%s", "%s"},' % t[:4])
L = open("runtime/src/lang.cpp", encoding="utf8").read(); A, B = "  // >>> challenges (tools/challenges_gen.py)\n", "  // <<< challenges\n"
block = A + "\n".join(lines) + "\n" + B
if A in L: L = L[:L.index(A)] + block + L[L.index(B) + len(B):]
else: i = L.index("\n};\nconst Text* find"); L = L[:i + 1] + block + L[i + 1:]
open("runtime/src/lang.cpp", "w", encoding="utf8", newline="\n").write(L); print(len(rows), "rows,", len(lines), "texts")
