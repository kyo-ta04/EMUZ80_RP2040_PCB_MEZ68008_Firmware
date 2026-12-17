# MS-BASIC for MEZ68008 簡易説明書（ファームウェア 0.07）

このファームウェアはデュアルブートで、起動時に EhBASIC と
**MS-BASIC 68K 64K** を選べます。この説明書は MS-BASIC 68K
側のものです。

BASIC 言語そのものの詳しい説明書は、msbasic-68k リポの
`mez64k-release/msbasic68k-64k-manual-2026-12-12.md`
（MS-BASIC 68K 64K 版説明書）にあります。本書は
ファームウェア側（シェル・スロット装置・転送）の
簡易説明です。

MS-BASIC 68K は、Microsoft が MIT ライセンスで公開した
6502 版 BASIC 公式ソースを MC68000 へ移植したもの
（R2.10 ツリーの 64K config）で、公式 6502 版の出力と
バイト一致するまで検証してあります。

0.04 で、$E010 帯の**スロット装置**（EMUC テープブロック
意味論のミラー）が載り、**LOAD / SAVE / FILES / OPEN 系
が使えるようになりました**（0.03 までは未実装）。
0.05 で、起動時に **DOS プロンプト（A> / B>）の
ミニシェル**が載り、BASIC を起動しなくてもファイル管理
（DIR / COPY / DEL / REN / TYPE）ができるように
なりました。
0.06 で、収録 MS-BASIC 68K 像を R2.9-64KB REV.1
（28970 バイト / BSD sum 3069）へ差し替えました。
USR ABI は破壊的変更です（shim なし：FAC 新配置
+0..+3 仮数long、+4 指数、+5 FACOV、+6 符号。
旧配置前提のユーザ機械語ルーチンは互換でありません）。
IF/WHILE の文字列条件は常に偽です（?TM にしない仕様）。
64K 像はインタプリタのみで、EMUC 側 RVM の配置重なり
（コンパイル版 INPUT/MKI$ 破損）の影響は受けていません。
意味論・unit 形式は不変です。
0.07 で、収録 MS-BASIC 68K 像を R2.10-64KB REV.1
（29372 バイト / BSD sum 4646）へ差し替えました。
R2.10「整理段」像への差し替えです：エラー入口表化、
行検索の可変ステップ疎索引化（線形走査退役）、
文字列 GC のアドレス窓分割収集化（原典方式退役）、
型旗の単一型コード化（INT の FP 影遅延化）。
意味論・unit 形式・BCOMP は不変、ASCIIART UNIT
321/A63D 不変です。
USR 境界契約は保持します（影実体化、USRTYP 鏡写し、
FACTYP=1＋FACINT で INT 結果宣言）。ただし FACTYP
セルは USR ABI 専用となり、式評価後に PEEK で
読んでも直近の FAC 型は反映されません。
速度は boss-compile −2.6%、ASCIIART は同一測定法で
interp +1.4% / RVM +1.0% の微減速です（予測未達を
受け入れ済み）。64K バナーは R2.10-64KB REV.1 です。

## 起動と選択

電源を入れると（またはリセットすると）ファームウェアが
DOS 式のプロンプトを出します（スロット一覧は起動時には
印字されません。`DIR` で表示できます）：

```
EMUZ80_RP2040 MEZ68008 - 0.07
...
A>
```

コマンドは行入力です（大文字小文字は問いません。BS で
修正、ESC / Ctrl-C で行を中止して再プロンプト）：

- `BASIC` で MS-BASIC 68K R2.10-64KB を起動
- `EHBASIC` で EhBASIC を起動（従来どおり）
- `.COM` ファイルは名前で起動できます（DOS 式）：
  `MSBASIC`、`B:MSBASIC`、`MSBASIC.COM` はいずれも
  MSBASIC.COM を起動します（下記）
- `TRANSFER` で A: スロットへの転送（下記）
- `DIR` / `COPY` / `DEL` / `REN` / `TYPE` / `DUMP` /
  `HELP` はミニシェルのファイル管理動詞（下記）
- `A:` / `B:` とだけ打つとカレントドライブが切り替わり、
  プロンプトも `A>` / `B>` に変わります
- 動詞でも `.COM` でもないコマンドは
  `Bad command or file name` と出ます

MS-BASIC 68K を選ぶと、ロードログの後にこう出ます：

```
MS-BASIC 68K R2.10-64KB loaded to memory (size=29372 bytes, sum=4646)
### MS-BASIC 68K ###
COPYRIGHT 1977 BY MICROSOFT CO.
PORTED FROM 6502 TO MC68000
R2.10-64KB REV.1
13312 BYTES FREE
READY.
```

（size / sum は焼き込んだ像のピンです。像を差し替えたら
変わります。）`READY.` が出たら普通の BASIC として
使えます。

終了は `SYSTEM` 文です。`SYSTEM: returning to shell..`
と出てシェルプロンプト `A>` へ戻ります（カレント
ドライブは A: に戻り、A: スロットの中身は保持され
ます）。バナーは再表示されません。もう一つの戻り方は
`Ctrl + \` でファームウェアを止めてから、下記の停止
メニューで `R` を押す形です。`R` はチップの
リセットではなくシェルプロンプトへの復帰で（カレント
ドライブは A: に戻ります）、USB 接続は
切れず、A: スロットの中身も保持されます（EhBASIC と
MS-BASIC の切り替えも電源を入れ直さずにできます）。

## ファイル（スロット装置）

スロット装置は $E010–$E01B のバイトレジスタ群で、
EMUC68000 のテープブロックと意味論が揃っています。

| ドライブ | スロット | 容量 | 性質 |
|---|---|---|---|
| A: | 0–3 | 各 32KB | SRAM。揮発（電源断・RP2040 のリセットで消える。停止メニュー `R` では保持） |
| B: | 4–35 | 目録分 | FLASH 焼き込みカタログ。読取専用 |

BASIC からはドライブ付きファイルスペックで使います：

```
FILES                  ← 一覧（A: と B:）
LOAD "B:ASCIIART.BAS"  ← B: から読み込み
RUN
SAVE "A:MYPROG.BAS"    ← A: へ保存
LOAD "A:MYPROG.BAS"
KILL "A:MYPROG.BAS"
OPEN "A:DATA.TXT" FOR OUTPUT AS #1
PRINT #1, "HELLO"
CLOSE #1
```

- 名前は 1–16 字（英数字と `. _ -`）。大文字化して保持
  されます。裸の名前はまず A: を探し、読み込み
  （LOAD / OPEN INPUT）では A: に無ければ B: カタログ
  へフォールバックします（`LOAD "ASCIIART.BAS"` で
  B: の絵が読めます）。保存は裸名でも A: へ入ります。
- FILES の各行は「名前・バイト数・R/W・sum・スロット
  番号（行末）」の順です。
- A: の空きスロットへの割当ては自動です（名前で保存
  すれば空きスロットに入ります）。
- B: へは書けません（`?FC ERROR`）。
- LOAD は装置の BSD sum と読み込み内容を照合し、不一致
  なら自動で巻き戻して再試行します（最大4試行）。
- A: スロットは 32KB です。64K 機で作れるプログラムの
  SAVE 長は現実的には約 13KB 級までなので、通常は
  収まります。32KB を超える書き込みは黙って切り捨て
  られます（EMUC の 1MB スロットと同じ既知の限界）。

B: カタログ（0.07 収録）：

| スロット | 名前 | サイズ | sum |
|---|---|---|---|
| 4 | ASCIIART.BAS | 314 | D05D |
| 5 | EHBASIC.COM | 16384 | 090C |
| 6 | MSBASIC.COM | 29372 | 1226 |

MIDSOAK.BAS と S7PROBE.BAS は 2026-12-11 にカタログから
外しました。MIDSOAK は EMUC 級（128KB クラス）向けの
文字列ソークで、64K 機では 12.97G cycles（10.286MHz で
約21分）かかり、しかも出力は最後の `MIDSOAK DONE` まで
一切ないため、実機ではハングに見えます。マスターは
リポの `bench-r27/` に残っており、TRANSFER で A: へ
送れば実行できます。

EHBASIC.COM / MSBASIC.COM は焼き込んだ BASIC 像そのもの
です（DIR / FILES に表示されます）。シェルの `BASIC` /
`EHBASIC` コマンドが起動するのはこの像で、名前での
起動（`MSBASIC` 等）でも同じ像が立ち上がります。BASIC の
`LOAD "B:MSBASIC.COM"` のような読み込みは意味を持ち
ません（プログラムテキストではないため `?FC ERROR`
になります）。COPY で A: へ複写してダンプ照合に使う
ことはできます。

カタログは `tools/gen_catalog.py` でマスターから生成
します（.COM 2件は ehbasic.c / msbasic68k.c の像配列を
参照し、複写はしません）。差し替えは uf2 再ビルド＋
再書き込みです。

## ミニシェル（DOS顔サブセット、0.05）

起動時の `A>` プロンプトがミニシェルです。BASIC を
起動しなくても、A: / B: スロットの確認と整理が
できます。コマンドは行入力で、動詞は大文字小文字を
問いません。BASIC プログラムの実行は BASIC の中で
`LOAD` → `RUN` してください。`.COM` ファイル（CPU 像）
は名前で起動できます（下記）。

| コマンド | 引数 | 動作 |
|---|---|---|
| `DIR` | 省略可 | 一覧。省略時はカレントドライブ。`DIR A:` / `DIR B:` でドライブ指定、ファイル名で単件表示 |
| `COPY` | 源、宛先（省略可） | 複写。宛先省略は同名で A: へ |
| `DEL` | ファイル | A: ファイルの削除（確認あり） |
| `REN` | 旧名、新名 | A: ファイルの改名（無名スロットへの名前付けも可） |
| `TYPE` | ファイル | 内容をテキスト表示（23行ごとに `-- More --`、ESC で中断） |
| `DUMP`（`PUNCH`） | ファイル | 内容を uuencode テキストで出力（PC へ取り出し。下記） |
| `BASIC` | — | MS-BASIC 68K R2.10-64KB を起動 |
| `EHBASIC` | — | EhBASIC を起動 |
| `TRANSFER` | スロット番号（省略可） | A: スロットへの転送（下記） |
| `A:` / `B:` | — | カレントドライブ切替（プロンプトが変わる） |
| `HELP`（`?`） | — | コマンド一覧 |

名前の書き方は BASIC のファイルスペックと同じです：
`名前`、`A:名前`、`B:名前`、スロット番号（`0`–`8` 等）、
`番号:名前`（COPY 宛先・REN 対象用）。裸の名前は読み
ではまずカレントドライブを探し、無ければもう一方へ
フォールバックします（A> では A→B、B> では B→A）。
書き込み先は常に A: です。ただし B> で裸の書き込み名
（DEL の対象、REN の旧名、COPY の宛先名）を書くと
`Write protect error` になります。明示の `A:名前` と
スロット番号はどちらのプロンプトでも使えます。COPY の
宛先省略は例外で、B> でも同名で A: へ入ります
（`B>COPY ASCIIART.BAS` の形）。

A: 内で名前が重複する操作（REN の新名、COPY の宛先名）
は `Duplicate file name` で拒否されます。B: への書き込み
系操作は `Access denied` です。ワイルドカードは
ありません（`*` `?` は `Invalid file name`）。

DIR の各行は BASIC の FILES と同じ書式です
（名前・バイト数・R/W・sum・スロット番号を行末に）。
末尾に `N file(s)` が出て、A: の一覧では空きスロット数
`M slot(s) free` も出ます。

COPY の上書きと DEL は `... (Y/N)?` の確認が出ます
（`Y` 以外は中止）。COPY の宛先に既存名を指定すると
そのスロットへ上書きし、無い名前は空きスロットへ
入ります。自分自身へのコピーは拒否されます。

エラー文言は DOS 式です（`File not found` /
`Invalid file name` / `Access denied` /
`Write protect error` / `Duplicate file name` /
`No free slot` / `Required parameter missing` /
`Too many parameters`）。BASIC の `?FC ERROR` とは
別体系です。

TYPE は生バイトをそのまま出します。ファイルの取り出し
（PC への保存）には DUMP を使ってください。

### .COM の名前起動

動詞に一致しない行は、DOS と同じく `.COM` ファイルの
起動として解釈されます：

- `MSBASIC` / `B:MSBASIC` / `MSBASIC.COM` / `B:MSBASIC.COM`
  はいずれも MSBASIC.COM を起動します（拡張子なしは
  `.COM` を補います）
- 裸の名前はカレントドライブから探し、無ければもう
  一方へフォールバックします。明示のドライブはその
  ドライブだけを探します
- `.COM` 以外の拡張子（`FOO.BAS` 等）、見つからない
  名前、引数付きの行（コマンドテールは非対応）は
  `Bad command or file name` です

起動はスロットのバイト列を CPU 像としてメモリ先頭へ
置いて実行する形です。A: へ複写した `.COM` も起動
できます（`COPY B:MSBASIC.COM` の後 `MSBASIC` は A: の
複写が立ち上がります）。像でないファイル（テキスト等）
を `.COM` 名で起動すると CPU が暴走します。その場合は
`Ctrl + \` の停止メニューで `R` を押して戻ってください。

### DUMP（PUNCH）

`DUMP ファイル` はスロットの内容を uuencode テキスト
で出力します（紙テープのパンチに相当）：

```
A>DUMP ASCIIART.BAS
begin 644 ASCIIART.BAS
M,3`@1D]2(%D]+3$R(%1/(#$R#0HR,"!&3U(@6#TM,SD@5$\@,SD-"C,P($-8
...
`
end
```

名前の解決は TYPE と同じです（裸名はカレントドライブ
優先、`.COM` も出せます）。ページングはありません。
行の合間に ESC / Ctrl-C を押すと中止します（ダンプ中に
打った次のコマンドは保持されます）。

PC 側の取り出し手順：

1. ターミナルで受信ログを開始する（Tera Term なら
   ログをバイナリで保存）
2. `DUMP ファイル名` を実行する
3. ログから `begin 644 ...` から `end` までを取り出し、
   uudecode する（PC の `uudecode` コマンド、または
   Python の `uu` モジュール等）
4. 復号したファイルがスロットのバイト列そのものです
   （BASIC の SAVE 形式は CRLF テキストなので、そのまま
   マスターとして使えます）

TRANSFER のペイロード形式とは別物です（DUMP 出力は
バイト数・sum のヘッダ行を持ちません。PC へ戻す時は
`tools/mkpayload.py` でペイロード形式に包んでから
TRANSFER してください）。

使用例：

```
A>DIR
0 file(s)  4 slot(s) free
A>B:
B>DIR
ASCIIART.BAS         314 R- D05D  4
EHBASIC.COM        16384 R- 090C  5
MSBASIC.COM        29372 R- 1226  6
3 file(s)
B>COPY ASCIIART.BAS
1 file(s) copied
B>DIR A:
ASCIIART.BAS         314 RW D05D  0
1 file(s)  3 slot(s) free
B>A:
A>BASIC
```

SRAM への影響：ミニシェルの作業領域はスタック上の
数百バイト（コマンド行バッファ 49 バイトを含む）のみで、
スロット装置の予算（memory 64KB＋スロット 128KB＋
テーブル約2KB＋SDK）に実質影響しません。

## PC との転送（シェル）

A: スロットは揮発なので、PC のマスター（テキスト
ファイル）を流し込む口がシェルにあります。

1. プロンプトで `TRANSFER` と打つ（`TRANSFER 1` の
   ようにスロット番号を付けてもよい）。
2. 番号を付けなかった場合はスロット番号 `0`–`3` を
   押す（ESC で中止）。
3. ペイロード形式のテキストをターミナルから送る
   （ファイル送信で可。30 秒無音で中止）。

ペイロード形式（EMUC の PC 転送形式と同形）：

```
<バイト数10進> <BSD sum 16進> <名前>
begin 644 <名前>
<uuencode 行>
`
end
```

マスターからペイロードを作るには同梱の
`tools/mkpayload.py` を使います：

```
python3 tools/mkpayload.py MYPROG.BAS > MYPROG.payload.txt
python3 tools/mkpayload.py --check MYPROG.payload.txt
```

受信側はバイト数で終端し、BSD sum で照合します。
不一致なら `NG:` を出してスロットを空にします。成功
すると `OK: A: slot n <- NAME (bytes, sum)` が出て
メニューへ戻ります。その後 `2` で BASIC を起動し、
`LOAD "A:NAME"` で読めます。

逆方向（A: の中身を PC へ書き出す）は停止メニューで
行います：BASIC 実行中に `Ctrl + \` を押すと
ファームウェアが止まり、

```
Halted. [0-3] dump A: slot  [L] list slots  [R] reboot
```

が出ます。`0`–`3` でそのスロットをペイロード形式で
書き出します（ターミナルのログ取りで受けてください。
`mkpayload.py --check` で照合できます）。`L` は DIR（両ドライブ）と
同じ一覧表示です。`R` で選択メニューへ戻ります
（USB 接続と A: の中身はそのまま保持されます）。
ミニシェルのコマンドはシェルプロンプト側で使えます。

## 使い方の基本

- プログラムは行番号付きで入力し、`RUN` で実行、`LIST`
  で表示、`NEW` で消去。いつもの BASIC と同じです。
- 実行中のプログラムは **CTRL-C** で止められます
  （`BREAK IN n`）。
- ターミナルからプログラムを貼り付ける時は、**1行ごとに
  10〜20 ミリ秒の間隔**を空けて送ってください（ACIA の
  受信バッファが1バイトしかないため、速く送ると取り
  こぼします）。行の終端は CR です。転送モード
  （`T`）はこの制約を受けません（ファイル送信可）。

## EhBASIC との違い（主なもの）

- **16進数は `&H` 記法**です（`$FF` ではなく `&HFF`）。
- 整数は 32 ビットで正確に扱えます（EhBASIC のような
  24 ビット丸めはありません）。
- 変数名は先頭2文字で識別されます（`ABC` と `ABD` は
  同じ変数扱い）。

## 拡張機能（主なもの）

- **&H リテラル**：`&H`＋16進数。
- **DEEK / DOKE / LEEK / LOKE**：2バイト／4バイト単位の
  メモリ読み書き。アドレスは**物理アドレス**です。
- **USR**：機械語ルーチンを呼べます。ベクタは
  $0734（10進 1844）のロングワードへルーチンの物理
  アドレスを置いて設定します。
- **INSTR**（文字列検索）、**ELSE**、**WHILE/WEND**、
  ラベル（`*LABEL`）、**PUSH/POP**、**SWAP**、**AUTO /
  EDIT / DELETE**、**RENUM** などが使えます。
  詳しくは MS-BASIC 68K のマニュアル
  （`redesign-manual-2026-12-04.md`）を参照してください。

## メモリマップとアドレス

| 領域 | 物理アドレス |
|---|---|
| BASIC 本体 | $0000〜$7215 |
| 作業域・側面領域 | $7300〜$AB7F |
| プログラム領域 | $AC00〜$DFFF（13312 BYTES FREE） |
| ACIA（コンソール） | $E000（データ）/ $E001（ステータス） |
| スロット装置 | $E010〜$E01B |
| スタック | $E100〜$FFFF |

PEEK / POKE / DEEK 系と USR のアドレスは**物理アドレス
そのまま**です。ダンプや逆アセンブルで見る番地と BASIC
の番地が一致します。$E000 ページ（$E000–$E0FF）は I/O
専用で、RAM としては使えません（読みは装置応答、
ACIA／スロット装置以外の書き込みは無視されます）。

PEEK / POKE / WAIT / DEEK / LEEK / DOKE / LOKE の
アドレスは $0000〜$FFFF の範囲で、65536 以上は
`?IQ ERROR` です（バスの回り込みで別名アクセスには
なりません）。開始アドレスが範囲内で $FFFF をまたぐ
DEEK / LEEK / DOKE / LOKE は、はみ出したバイトが
$0000 側へ回り込みます。USR ベクタの値には制限が
ありません（65536 以上は回り込んで実行されます）。
EMUC 用プログラムの $80E001 のようなアドレス直書きは
この機では `?IQ ERROR` になるので、実アドレス
（$E001 等）へ書き換えてください。

## 制限・未実装

- A: スロットは揮発です。永続化は PC 側マスター
  （転送で出し入れ）と B: 焼き込みカタログで行います。
  実行中の FLASH 書き込み（A:→B: 昇格）は将来段です。
- RVM / BCOMP（コンパイラ）は 64K 機には含まれません
  （DOS 級の機能のため）。
- プログラムテキストは ASCII のみ対応です（日本語は
  対象外）。

## 動作確認の目安

- `LOAD "B:ASCIIART.BAS"` → `RUN` で Mandelbrot 描画が
  完走します（68008 実機 10MHz 級で数分）。
- MIDSOAK / S7PROBE を回したい場合は `bench-r27/` の
  マスターを TRANSFER で A: へ送ってから `RUN` します
  （MIDSOAK は約21分・無出力の長時間テストです）。

---
素性：MS-BASIC 68K 64K Rev.1（R2.10 土台、r28-64k
ターゲット）。像の生成は `tools/gen_image.py`、カタログ
生成は `tools/gen_catalog.py`、スロット装置の仕様は
`slotdev.h` の冒頭コメントが正本です。
