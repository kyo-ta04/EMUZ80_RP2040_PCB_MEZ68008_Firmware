# MS-BASIC for MEZ68008 簡易説明書（ファームウェア 0.04）

このファームウェアはデュアルブートで、起動時に EhBASIC と
**MS-BASIC 68K 64K** を選べます。この説明書は MS-BASIC 68K
側のものです。

MS-BASIC 68K は、Microsoft が MIT ライセンスで公開した
6502 版 BASIC 公式ソースを MC68000 へ移植したもの
（R2.8 ツリーの 64K config）で、公式 6502 版の出力と
バイト一致するまで検証してあります。

0.04 で、$E010 帯の**スロット装置**（EMUC テープブロック
意味論のミラー）が載り、**LOAD / SAVE / FILES / OPEN 系
が使えるようになりました**（0.03 までは未実装）。

## 起動と選択

電源を入れると（またはリセットすると）ファームウェアが
B: カタログと A: スロットの状態を印字して、選択メニューを
出します：

```
EMUZ80_RP2040 MEZ68008 - 0.04
...
B: catalog (3 files):
  slot 4  ASCIIART.BAS       314 bytes  sum D05D
  slot 5  MIDSOAK.BAS       2294 bytes  sum 815D
  slot 6  S7PROBE.BAS        199 bytes  sum 7210
A: slots (SRAM, volatile):
  slot 0  (unnamed)            0 bytes  sum 0000
  ...
Select BASIC: [1] EhBASIC  [2] MS-BASIC 68K 64K  [T] transfer to A:  [L] list slots
```

- `2` を押すと MS-BASIC 68K 64K
- `1` で EhBASIC（従来どおり）
- `T` で A: スロットへの転送モード（下記）
- `L` でスロット一覧の再印字
- その他のキーは無視されます（0.03 の「その他のキー =
  EhBASIC」は廃止）

MS-BASIC 68K を選ぶと、ロードログの後にこう出ます：

```
MS-BASIC 68K 64K loaded to memory (size=29206 bytes, sum=40880)
### MS-BASIC 68K ###
COPYRIGHT 1977 BY MICROSOFT CO.
PORTED FROM 6502 TO MC68000
64K REV.1
13312 BYTES FREE
READY.
```

（size / sum は焼き込んだ像のピンです。像を差し替えたら
変わります。）`READY.` が出たら普通の BASIC として
使えます。

終了は `SYSTEM` 文でリセットベクタへ戻ります（バナーが
再表示されます。選択メニューへは戻りません）。メニューへ
戻りたい時は `Ctrl + \` でファームウェアを止めてから、
下記の停止メニューで `R` を押します。`R` はチップの
リセットではなく選択メニューへの復帰で、USB 接続は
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
  されます。裸の名前は A: として扱われます。
- A: の空きスロットへの割当ては自動です（名前で保存
  すれば空きスロットに入ります）。
- B: へは書けません（`?FC ERROR`）。
- LOAD は装置の BSD sum と読み込み内容を照合し、不一致
  なら自動で巻き戻して再試行します（最大4試行）。
- A: スロットは 32KB です。64K 機で作れるプログラムの
  SAVE 長は現実的には約 13KB 級までなので、通常は
  収まります。32KB を超える書き込みは黙って切り捨て
  られます（EMUC の 1MB スロットと同じ既知の限界）。

B: カタログ（0.04 収録）：

| スロット | 名前 | サイズ | sum |
|---|---|---|---|
| 4 | ASCIIART.BAS | 314 | D05D |
| 5 | MIDSOAK.BAS | 2294 | 815D |
| 6 | S7PROBE.BAS | 199 | 7210 |

カタログは `tools/gen_catalog.py` でマスターから生成
します。差し替えは uf2 再ビルド＋再書き込みです。

## PC との転送（起動メニュー）

A: スロットは揮発なので、PC のマスター（テキスト
ファイル）を流し込む口が起動メニューにあります。

1. 起動メニューで `T` を押す。
2. スロット番号 `0`–`3` を押す（ESC で中止）。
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
`mkpayload.py --check` で照合できます）。`R` で
選択メニューへ戻ります（USB 接続と A: の中身は
そのまま保持されます）。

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
- `LOAD "B:MIDSOAK.BAS"` → `RUN` で文字列 GC の
  ソークテストが走り、最後に `MIDSOAK DONE` で
  終わります（実機では数十分級の長時間テストです）。
- `LOAD "B:S7PROBE.BAS"` → `RUN` は R2.7 拡張の
  プローブです。

---
素性：MS-BASIC 68K 64K Rev.1（R2.8 土台、r28-64k
ターゲット）。像の生成は `tools/gen_image.py`、カタログ
生成は `tools/gen_catalog.py`、スロット装置の仕様は
`slotdev.h` の冒頭コメントが正本です。
