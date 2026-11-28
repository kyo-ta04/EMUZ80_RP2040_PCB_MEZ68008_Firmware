# MS-BASIC 68K — MEZ08 構成ソース（凍結スナップショット）

このフォルダは MS-BASIC 68K Phase 1 のソース一式の凍結
スナップショットです。出自：msbasic-68k リポジトリの
`phase1/`（2026-11-26 時点、新バナー版）をそのままコピー
したもので、正本（マスター）は msbasic-68k リポジトリ側に
あります。汎用的な Phase 1 の変更はマスター側からこちらへ
一方向に流れます（このフォルダ側の編集は MEZ 固有のもの
だけに留める約束）。

MS-BASIC 68K は Microsoft が MIT ライセンスで公開した
6502 版 BASIC 公式ソース（microsoft/BASIC-M6502）の
MC68000 移植です。

## 中身

- `parts/` — ソース部品一式。MEZ08 固有は
  `10-config-mez08.asm`（メモリ配置）と
  `65-banner-m.asm`（MS-BASIC 68K バナー）。物理
  バリアント固有は `10-config-mez08p.asm` と
  `65-banner-p.asm` / `65-banner-q.asm`
- `build.py` — ビルドスクリプト
- `run_mez08.py` — 検証ゲート（実行には msbasic-68k
  リポジトリ側の emu・ゴールデンが必要。通常はマスター側で
  実行する）
- `run_mez08p.py` — 物理バリアントの検証ゲート（同上）
- `SPEC.md` — 64K 版の簡易仕様書

## ビルド方法

前提：アセンブラ **asm68k-py**（作者の 68000 アセンブラ、
`build.py` 冒頭の `ASM68K` パスを環境に合わせて変更）。

```
python3 build.py ext-mez08   # 本命（拡張版、ファーム同梱）
python3 build.py mez08       # 忠実版
python3 build.py ext-mez08p  # 物理バリアント（拡張版）
python3 build.py mez08p      # 物理バリアント（忠実版）
```

生成物 `msbasic68k-mez08-ext.bin`（14,344 バイト、
BSD sum 40766）がファームウェアの `msbasic68k.c` の中身です。

## 物理バリアント（mez08p / ext-mez08p）

MEZ08 と同じメモリ配置のまま、BASIC から見える
PEEK / POKE / DEEK 系と USR のアドレスだけを**物理
アドレスそのまま**にした別バリアント（2026-11-28 追加）。
ダンプ・逆アセンブル・BASIC で番地の数字が一致する：
ゼロページは実アドレス $4200、ACIA は実アドレス
$E000/$E001、範囲外（負数と 65536 以上）は `?IQ ERROR`
でマスクはしない。切り替えは設定値 `ADDRBASE` 1個
（論理版 = ZPBASE、物理版 = 0）で、変換箇所は GETADR と
USRFN の2か所だけ。バナーの識別行が
`MEZ08-P REV.1` / `MEZ08-EXT-P REV.1` になる。

生成物：`msbasic68k-mez08p.bin`（13,374 バイト、
BSD sum 5900）、`msbasic68k-mez08p-ext.bin`
（14,346 バイト、BSD sum 55274）。論理版との差は
バナー識別行の +2 バイトのみ。検証はマスター側で
`run_mez08p.py` 140項目全PASS（ASCIIART ゴールデン
一致を含む）。**ファームウェア 0.03 の同梱イメージは
この物理版（ext-mez08p）**で、論理版はソースから
ビルドして使う形になった。

## 配置（MEZ08 構成）

| 領域 | 物理アドレス |
|---|---|
| コード | $0000〜 |
| 作業域（ZP） | $4200〜 |
| FN 定義表 | $4600〜 |
| プログラム領域 | $4900〜 |
| 空きの天井（MEMSIZ） | $E000 |
| スタック | $10000（バス上は $FFFF から下降） |

BYTES FREE は 38,656。コンソール ACIA は $E000/$E001
（bit0=受信あり、bit1=送信可）で、Phase 1 本家の想定と
同じです。

同期：2026-11-28、check_parity.py と run_mez08.py を phase1/（マスター）から同期（§2b パリティ gate 付き）。流れは msbasic-68k → mez の一方向のみ。
同期：2026-11-28、物理バリアント（mez08p / ext-mez08p）を phase1/（マスター）から同期。ADDRBASE 導入に伴う共通部品の差分（設定4種・64-core-b3・70-ext1）を含む。論理版の生成物はバイト不変（ピン据え置き）を確認済み。
