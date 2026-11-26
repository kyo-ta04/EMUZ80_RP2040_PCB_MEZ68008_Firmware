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
  `65-banner-m.asm`（MS-BASIC 68K バナー）
- `build.py` — ビルドスクリプト
- `run_mez08.py` — 検証ゲート（実行には msbasic-68k
  リポジトリ側の emu・ゴールデンが必要。通常はマスター側で
  実行する）
- `SPEC.md` — 64K 版の簡易仕様書

## ビルド方法

前提：アセンブラ **asm68k-py**（作者の 68000 アセンブラ、
`build.py` 冒頭の `ASM68K` パスを環境に合わせて変更）。

```
python3 build.py ext-mez08   # 本命（拡張版、ファーム同梱）
python3 build.py mez08       # 忠実版
```

生成物 `msbasic68k-mez08-ext.bin`（14,344 バイト、
BSD sum 40766）がファームウェアの `msbasic68k.c` の中身です。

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
