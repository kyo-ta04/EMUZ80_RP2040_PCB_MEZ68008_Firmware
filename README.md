# EMUZ80_RP2040_PCB_MEZ68008_Firmware

![EMUZ80_RP2040_PCB_MEZ68008](./img/img1.jpg)

@tendai22plus さんの **EMUZ80_RP2040_PCB** と @S_Okue さんの **MEZ68008** を使って、Z80 DIP40の信号を組み替え MC68008 を動作させることができます。

作者: DragonBallEZ

## 概要

秋月電子通商 AE-RP2040で MC68008が動作する EMUZ80_RP2040_PCB用のファームウェアです。

- RP2040 が 64KB RAM と MC6850 互換 ACIA (0xE000/0xE001) をエミュレート
- RP2040 デュアルコア + 直接 SIO アクセスによる高速バスエミュレーション
- USB CDC (stdio_usb) 経由でシリアルをブリッジ
- 起動時は DOS 式プロンプト `A>` / `B>` のミニシェル（0.05 で追加、現行 0.09）。EhBASIC (Enhanced 68k BASIC v3.54) と MS-BASIC 68K 64K をコマンドで起動
- MS-BASIC 68K は Microsoft の 6502 版 BASIC 公式ソース (MIT) の MC68000 移植（R2.12a ツリーの 64K config、像ピン 29340 バイト / BSD sum 29428。詳細は [MANUAL.md](MANUAL.md)、技術仕様は [SPEC.md](https://github.com/kyo-ta04/msbasic-68k/blob/main/SPEC.md)、言語の説明は [64K BASIC 説明書](https://github.com/kyo-ta04/msbasic-68k/blob/main/mez64k-release/msbasic68k-64k-manual-2026-12-12.md)）
- 0.06 で収録像を R2.9-64KB REV.1 へ差し替え。USR ABI は破壊的変更（shim なし、FAC 新配置）、IF/WHILE 文字列条件は常に偽。64K 像は EMUC 側 RVM 配置重なりの影響なし。意味論・unit 形式は不変
- 0.07 で収録像を R2.10-64KB REV.1（29372 バイト / BSD sum 4646）へ差し替え。R2.10「整理段」：エラー入口表化、行検索の可変ステップ疎索引化（線形走査退役）、文字列 GC のアドレス窓分割収集化（原典方式退役）、型旗の単一型コード化（INT の FP 影遅延化）。意味論・unit 形式・BCOMP は不変、ASCIIART UNIT 321/A63D 不変。USR 境界契約は保持（影実体化、USRTYP 鏡写し、FACTYP=1＋FACINT で INT 結果宣言）するが、FACTYP セルは USR ABI 専用となり、式評価後に PEEK で読んでも直近の FAC 型は反映されない。速度は boss-compile −2.6%、ASCIIART は同一測定法で interp +1.4% / RVM +1.0% の微減速（予測未達を受け入れ済み）
- 0.09 で収録像を R2.12a-64KB REV.1（29340 バイト / BSD sum 29428）へ差し替え。R2.12a 潜在バグ修正（SUBBUF ガード、無効スロット LOAD/OPEN `?FC`、SAVE 切り捨て `?FC`）。通常プログラムの意味論は不変。
- 0.08 で収録像を R2.12-64KB REV.1（29276 バイト / BSD sum 34624）へ差し替え。R2.11 取り込み（0.08 提案）は未実施のまま飛ばし、未使用の次 rev として 0.08 を使用。R2.12「整理段」：FOR/WHILE フレーム・一時記述子・TEMPF/RNDX の FAC 像整形、GOSUB marker 廃止、FAC 文字列像化に加え、**文字列 255 文字上限を撤廃（上限 65,535 文字、意味論変更）**。unit 形式 MBC1 → MBC2 化は 64K インタプリタ単体では影響なし（旧 unit 再生成が必要なのは RVM 側）。MKF$/CVF は packed 5B 維持、1 行 255 字仕様は維持、トークン $FE 拡張接頭予約宣言
- スロット装置（$E010–$E01B）：A: は SRAM スロット 4 個 × 32KB（揮発）、B: は FLASH 焼き込みカタログ（読取専用）。BASIC の LOAD / SAVE / FILES / OPEN 系が使える
- ミニシェル動詞：DIR / COPY / DEL / REN / TYPE / DUMP（PUNCH）/ HELP / BASIC / EHBASIC / TRANSFER。`.COM` は名前で起動可（`MSBASIC`、`B:MSBASIC` 等）。BASIC の `SYSTEM` 文でシェルへ戻る
- システムクロック 過電圧オーバークロック対応（デフォルト 288MHz）
- PWM による CPU クロック出力（デフォルト 10MHz）

## 対象ハードウェア

- 秋月電子通商 AE-RP2040
- @tendai22plus さん作 EMUZ80_RP2040_PCB
- @S_Okue さん作 MEZ68008 (MC68008 用アダプタ)

## ピン割り当て

| GPIO | 信号   | 方向     | 説明                     |
|------|--------|----------|--------------------------|
| 0-15 | A0-A15 | IN       | アドレスバス             |
| 16-23| D0-D7  | IN/OUT   | データバス               |
| 24   | AS     | IN       | Address Strobe           |
| 25   | R/W    | IN       | Read/Write               |
| 26   | DS     | IN       | Data Strobe              |
| 27   | DTACK  | OUT      | Data Transfer Acknowledge|
| 28   | RESET  | OUT (OD) | リセット                 |
| 29   | CLK    | OUT (PWM)| 68008 用クロック         |

## 回路図
![回路図1](./img/img2.jpg)
![回路図2](./img/img3.jpg)

## ビルド方法

### 必要環境
- Raspberry Pi Pico SDK (2.2.0 推奨)
- CMake + Ninja または Make
- ARM GCC ツールチェイン

### ビルド手順 (例: Windows + VS Code + Pico Extension)

```powershell
# このディレクトリで
mkdir build
cd build
cmake ..
ninja   # または make
```

ビルド成果物:
- `EMUZ80_RP2040_PCB_MEZ68008_Firmware.uf2`
- `.hex`, `.bin`, `.elf` なども生成されます

ボードの BOOTSEL ボタンを押しながら USB 接続 → UF2 をドロップして書き込み。

## 使い方

1. ファームウェアを書き込む
   - `EMUZ80_RP2040_68008_MSBAS.uf2` または `EMUZ80_RP2040_68008_10MHz.uf2`
2. USB シリアルでターミナル接続（例: Tera Term, PuTTY, minicom）
3. 起動するとミニシェルのプロンプト `A>` が出ます
   - `BASIC` または `MSBASIC`（`B:MSBASIC`、`MSBASIC.COM` でも可）: MS-BASIC 68K 64K を起動
   - `EHBASIC`: EhBASIC を起動
   - `DIR` でファイル一覧、`B:` / `A:` でカレントドライブ切替（プロンプトが `B>` / `A>` に変わる）
   - `HELP` でコマンド一覧
4. BASIC が起動したら通常の BASIC として使えます

B: カタログ（0.09 収録）：

| スロット | 名前 | サイズ | sum |
|---|---|---|---|
| 4 | ASCIIART.BAS | 314 | D05D |
| 5 | EHBASIC.COM | 16384 | 090C |
| 6 | MSBASIC.COM | 29340 | 72F4 |

**BASIC の終了方法**: MS-BASIC 68K では `SYSTEM` 文でシェルへ戻ります（A: スロットの中身は保持）。もう一つの戻り方は `Ctrl + \` (0x1C) で停止メニューを出し、`R` でシェルへ復帰する形です（USB 接続と A: の中身は保持されます）。

ファイルの出し入れは、シェルの `TRANSFER`（PC → A: スロット）と `DUMP`（スロット → PC、uuencode テキスト）で行います。手順の詳細は [MANUAL.md](MANUAL.md) を参照してください。技術仕様は [SPEC.md](https://github.com/kyo-ta04/msbasic-68k/blob/main/SPEC.md)、BASIC の言語説明は [64K BASIC 説明書](https://github.com/kyo-ta04/msbasic-68k/blob/main/mez64k-release/msbasic68k-64k-manual-2026-12-12.md) にあります。

### 設定変更（上級者向け）
`EMUZ80_RP2040_PCB_MEZ68008_Firmware.c` 冒頭の
```c
#define TARGET_SYS_CLK_KHZ 288000
```
と
```c
float desired_freq = 10000000.0f;    // CLK周波数
```
を編集して再ビルド。

## 実行例

![実行例1](./img/img5.png)
![実行例2](./img/img4.png)

## ファイル構成

- `EMUZ80_RP2040_PCB_MEZ68008_Firmware.c` - メイン（C言語版 / 推奨。ミニシェルのグルー部を含む）
- `EMUZ80_RP2040_PCB_MEZ68008_Firmware.py` - MicroPython 参考実装
- `slotdev.h` - スロット装置（$E010–$E01B、A: 4×32KB SRAM ＋ B: カタログ）
- `minishell.h` - ミニシェルの純粋部（コマンド解析・名前解決・DIR 整形・uuencode）
- `flash_catalog.h` - B: カタログ（生成物。`tools/gen_catalog.py` で再生成）
- `ehbasic.c` / `ehbasic.h` - EhBASIC イメージ
- `msbasic68k.c` / `msbasic68k.h` - MS-BASIC 68K 64K イメージ（29340 バイト / BSD sum 29428。`tools/gen_image.py` で再生成）
- `tools/` - 生成器（gen_image / gen_catalog / mkpayload）とホストテスト（slotdev_host_test.c、minishell_host_test.c。Pico SDK なしで `gcc -I. tools/*_host_test.c` で実行可）
- `MANUAL.md` - MS-BASIC 68K 簡易説明書（ミニシェル・スロット装置の利用法）
- [SPEC.md](https://github.com/kyo-ta04/msbasic-68k/blob/main/SPEC.md) - 機械・スロット装置・ファイル形式の技術仕様（msbasic-68k リポ）
- [64K BASIC 説明書](https://github.com/kyo-ta04/msbasic-68k/blob/main/mez64k-release/msbasic68k-64k-manual-2026-12-12.md) - MS-BASIC 68K 64K 版の言語説明書（msbasic-68k リポ）
- `msbasic68k/` - MS-BASIC 68K のソース一式（凍結スナップショット、ビルド方法は同フォルダの README）
- `CMakeLists.txt` - Pico SDK 用ビルド設定

## 謝辞

- **電脳伝説さん(@vintagechips)さん** EMUZ80の作者
- **@tendai22plus さん** — EMUZ80_RP2040_PCB の作者
- **@S_Okue さん** — MEZ68008 の作者
- **Lee Davison 氏** — EhBASIC (Enhanced BASIC) の作者
- **Microsoft** — 6502 版 BASIC ソースの公開 (MIT License)
- Raspberry Pi Foundation / Pico SDK チーム
- EMUZ80 シリーズおよび 68000 関連の先駆的なプロジェクトに貢献された方々

## ライセンス

MIT License

Copyright (c) 2026 DragonBallEZ

詳細は [LICENSE](LICENSE) を参照してください。  
**※各プロジェクトのライセンスは各々個別にご確認下さい。**
