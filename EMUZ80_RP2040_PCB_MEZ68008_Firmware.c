/*
 * EMUZ80_RP2040_PCB_MEZ68008_Firmware
 *
 * @tendai22plus さんの EMUZ80_RP2040_PCB と
 * @S_Okue さんの MEZ68008 を使って、
 * Z80 DIP40 フットプリントに MC68008 を組み替えて動作させるための
 * RP2040 ファームウェアです。
 *
 * 秋月電子通商 AE-RP2040 ボード上で動作。
 * RP2040 が 64KB RAM + MC6850 互換 ACIA (0xE000) をエミュレート。
 *
 * 0.04 (Step 5): $E010-$E01B にスロット装置を追加
 * (EMUC テープブロック意味論のミラー。A: 4x32KB SRAM、
 * B: 焼き込みカタログ。詳細は slotdev.h と MANUAL.md)。
 *
 * 0.05: DOS プロンプト (A> / B>) のミニシェルを追加
 * (DIR / COPY / DEL / REN / TYPE / DUMP / HELP / BASIC /
 * EHBASIC / TRANSFER、ドライブ切替と .COM 名前起動つき。
 * BASIC SYSTEM は SYSCTL 終了要求でシェルへ戻る。
 * 詳細は minishell.h と MANUAL.md)。
 *
 * 0.06: MS-BASIC 68K 像を R2.9-64KB REV.1
 * (28970 bytes, BSD sum 3069) へ差し替え。
 * USR ABI は破壊的変更 (shim なし、FAC 新配置)。
 *
 * 0.07: MS-BASIC 68K 像を R2.10-64KB REV.1
 * (29372 bytes, BSD sum 4646) へ差し替え。
 * R2.10「整理段」(エラー入口表化、行検索の疎索引化、
 * 文字列 GC のアドレス窓分割収集化、型旗の単一型
 * コード化)。意味論・unit 形式は不変。USR 境界契約は
 * 保持するが、FACTYP セルは USR ABI 専用となり、式
 * 評価後に PEEK で読んでも直近の FAC 型は反映されない。
 *
 * 0.08: MS-BASIC 68K 像を R2.12-64KB REV.1
 * (29276 bytes, BSD sum 34624) へ差し替え。
 * R2.11 取り込み (0.08 提案) は未実施のまま飛ばし、
 * 未使用の次 rev として 0.08 を使う。R2.12「整理段」
 * (FOR/WHILE フレーム・一時記述子・TEMPF/RNDX の
 * FAC 像整形、GOSUB marker 廃止、FAC 文字列像化) に
 * 加え、文字列 255 文字上限を撤廃 (上限 65,535、
 * 意味論変更)。unit 形式 MBC2 化は 64K インタプリタ
 * 単体では影響なし。MKF$/CVF は packed 5B 維持、
 * 1 行 255 字仕様は維持。
 *
 * 0.09: MS-BASIC 68K 像を R2.12a-64KB REV.1
 * (29340 bytes, BSD sum 29428) へ差し替え。
 * R2.12a 潜在バグ修正 (SUBBUF ガード: 次元 16 以上
 * ?BS / 添字入れ子 9 段以上 ?OM、無効スロット
 * LOAD/OPEN ?FC、SAVE 容量超過切り捨て ?FC)。
 * 通常プログラムの意味論・unit 形式は不変。
 *
 * Author:  DragonBallEZ
 * License: MIT
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "hardware/pwm.h"
#include "hardware/clocks.h"
#include "hardware/structs/sio.h"
#include "pico/platform.h" 
#include "hardware/vreg.h"
#include "pico/multicore.h"
#include "tusb.h" // TinyUSB

#define ACIAD 0xE000
#define ACIAC 0xE001
#define MEMORY_SIZE 65536

// === Easy Overclock Configuration ===
// Change this one value to switch clock speed (under 300MHz recommended)
// Common good values: 200000, 250000, 266667, 280000
// #define TARGET_SYS_CLK_KHZ 300000
#define TARGET_SYS_CLK_KHZ 288000

// Pin assignments (EMUZ80_AE_RP2040 + MEZ68008 style)
#define ADDR_BASE 0
#define DATA_BASE 16
#define AS_PIN    24
#define RW_PIN    25
#define DS_PIN    26
#define DTACK_PIN 27
#define RESET_PIN 28
#define CLK_PIN   29

// Direct SIO masks for fast GPIO
#define DATA_MASK   (0xFFu << 16)   // GPIO16-23
#define DATA_SHIFT  16
#define DS_MASK     (1u << DS_PIN)
#define RW_MASK     (1u << RW_PIN)

#define DTACK_MASK (1u << DTACK_PIN)

// 68000 memory emulation area (64KB).  No 64KB alignment: busemu
// indexes mem[adrs] through a base register, so alignment buys
// nothing and the 64KB section alignment wasted up to 64KB of
// RAM (0.04 link overflow: RAM overflowed by 77304 bytes).
static uint8_t __attribute__((aligned(4))) __not_in_flash("bus_memory")  memory[MEMORY_SIZE];

// Flag to indicate if the bus emulation is running (shared between cores)
static volatile bool    __attribute__((section(".scratch_x"))) emu_flg = false;  

#include "ehbasic.h"  // EhBASIC program image
#include "msbasic68k.h"  // MS-BASIC 68K program image
#include "slotdev.h"  // slot device $E010-$E01B (Step 5)
#include "minishell.h"  // mini-shell pure part (0.05)
_Static_assert(MS_NAME_MAX == SLOT_NAME_MAX, "name cap mismatch");
// #include "ehbasic030.h"  // EhBASIC program image

static void load_to_memory(uint8_t *mem, const uint8_t *data, size_t len, uint16_t offset) {
    memcpy(mem + offset, data, len);
}

// Fast direct SIO register access (bypassing SDK for speed)
static inline void drive_data_fast(uint8_t data) {
    uint32_t bits = (uint32_t)data << DATA_SHIFT;
    sio_hw->gpio_out = (sio_hw->gpio_out & ~DATA_MASK) | bits;
    sio_hw->gpio_oe_set = DATA_MASK;
}

static inline void release_data_bus_fast(void) {
    sio_hw->gpio_oe_clr = DATA_MASK;
}

static inline uint32_t read_gpio_all(void) {
    return sio_hw->gpio_in;
}

// DTACK direct SIO control (for speed in busemu)
static inline void dtack_low(void)  { sio_hw->gpio_out = sio_hw->gpio_out & ~DTACK_MASK; }  // assert (active low)
static inline void dtack_high(void) { sio_hw->gpio_out = sio_hw->gpio_out |  DTACK_MASK; }  // deassert (high)

// 自動で最適な wrap / clkdiv を計算して PWM 周波数を設定する関数
static void pwm_set_frequency(uint slice_num, uint chan, float freq_hz) {
    uint32_t sys_hz = clock_get_hz(clk_sys);
    
    // 1周期あたりのシステムクロック数
    float period = (float)sys_hz / freq_hz;
    
    uint16_t wrap;
    float div;
    
    if (period > 65536.0f) {
        // 低周波数 → wrap最大 + 分周器を使う
        wrap = 0xFFFF;
        div = period / 65536.0f;
    } else {
        // 高周波数 → 分周器=1.0 で wrap を小さくする
        div = 1.0f;
        wrap = (uint16_t)(period - 1.0f);
        // 安全のため上限
        if (wrap > 0xFFFF) wrap = 0xFFFF;
    }
    
    pwm_config cfg = pwm_get_default_config();
    pwm_config_set_clkdiv(&cfg, div);
    pwm_config_set_wrap(&cfg, wrap);
    pwm_init(slice_num, &cfg, true);
    pwm_set_chan_level(slice_num, chan, wrap / 2);
    
    // 実際に出た周波数を表示（デバッグ用）
    float actual_freq = (float)sys_hz / ((wrap + 1ULL) * div);
    printf("PWM: target=%0.3fMHz  actual=%0.3fMHz  wrap=%u  div=%.4f\n",
           freq_hz / 1000000.0f, actual_freq / 1000000.0f, wrap, div);
}


// 通信専用のコア0,1で共有するUART通信のためのグローバル変数
static volatile uint8_t __attribute__((section(".scratch_x"))) uart_tx_data; // 送信データバッファ(Z80からPicoへ: 1バイト)
static volatile uint8_t __attribute__((section(".scratch_x"))) uart_rx_data; // 受信データバッファ(PicoからZ80へ: 1バイト)
static volatile bool __attribute__((section(".scratch_x"))) uart_tx_ready; // 送信可フラグ (true=Ready, false=Busy)
static volatile bool __attribute__((section(".scratch_x"))) uart_rx_ready; // 受信完了フラグ (true=Ready, false=Empty)

static volatile bool __attribute__((section(".scratch_x"))) exit_flag = false;


//
// コア1 のエントリポイント　バスエミュレーション
//
void __time_critical_func(busemu)(void) {
    uint8_t * const mem = memory;   // ベースアドレスを一度だけレジスタにロード
    uart_tx_data = 0;      // 送信データ初期化
    uart_rx_data = 0;      // 受信データ初期化
    uart_tx_ready = true;  // 送信準備完了
    uart_rx_ready = false; // 受信バッファは空

    while (!(read_gpio_all() & DS_MASK)) {  // DS low(active) → wait for high
        tight_loop_contents(); 
    }
    while (true) {
        while (read_gpio_all() & DS_MASK) { // DS high (inactive) → wait for falling edge
            tight_loop_contents(); 
        }
        uint32_t gpio = read_gpio_all();
        uint16_t adrs = gpio & 0xFFFFu;
        uint8_t data;

        if (__builtin_expect((adrs & 0xFF00u) != 0xE000u, 1)) { // メモリアクセス
            dtack_low();                // DTACK low to acknowledge immediately
            if (gpio & RW_MASK) {       // Read cycle: CPU is reading from us → drive data bus
                data = mem[adrs];
                drive_data_fast(data);
                while (!(read_gpio_all() & DS_MASK)) { } // DS  low (active) → wait for rising edge
                release_data_bus_fast();
                dtack_high();     // DTACK high to acknowledge immediately
            } else {
                data = (gpio >> DATA_SHIFT) & 0xFFu;
                mem[adrs] = data;
                while (!(read_gpio_all() & DS_MASK)) { } // DS  low (active) → wait for rising edge
                dtack_high();           // DTACK high to acknowledge immediately
            }
        } else {                                            // I/Oアクセス
            //  I/O writes: only ACIAD/slot device; $E001-$E0FF dropped (no RAM shadow, EhBASIC-safe).
            if (gpio & RW_MASK) {                   // I/O Read 
                if (adrs == ACIAC) {    // Status: bit0 (RDRF) = 1 if input char available
                    data = uart_rx_ready ? 0x01 : 0x00;  // RDRF
                    if (uart_tx_ready) {
                        data |= 0x02;   // TDRE set
                    }
                } else if (adrs == ACIAD) { // Data: return char if available, else 0
                    data = uart_rx_ready ? uart_rx_data : 0;
                    uart_rx_ready = false;  // consume the char
                } else if (adrs >= SLOT_BASE && adrs <= SLOT_BASE + 11u) {
                    data = slotdev_read(adrs - SLOT_BASE);
                } else {
                    data = 0;
                }
            }
            drive_data_fast(data);
//            printf("RW=%d ADRS=%04X DATA=%02X\n", rw, adrs, data);
            
            dtack_low();  // DTACK low to acknowledge immediately
        } else {        // Write cycle
            data = (gpio >> DATA_SHIFT) & 0xFFu;
            if ((adrs & 0xFF00u) == 0xE000u) {
                // I/O page: only ACIAD and the slot device take
                // writes.  0.03 let $E001-$E0FF writes land in a
                // RAM shadow (mem[adrs]); nothing depended on it
                // (reads of the page never returned RAM), so
                // dropping them is EhBASIC-safe: an ACIA control
                // write to $E001 was already a no-op in effect.
                if (adrs == ACIAD) {
                    if (uart_tx_ready) {       // 送信可能な場合のみ送信データを格納
                        uart_tx_data = data;
                        uart_tx_ready = false; // mark as busy
                    } else {               // 送信中の場合は無視する（バッファオーバーフロー防止）
                    }
                } else if (adrs >= SLOT_BASE && adrs <= SLOT_BASE + 11u) {
                    slotdev_write(adrs - SLOT_BASE, data);
                }
            } else {
                mem[adrs] = data;
            }
//            printf("RW=%d ADRS=%04X DATA=%02X\n", rw, adrs, data);
            dtack_low();  // DTACK low to acknowledge immediately
        }
        while (!(read_gpio_all() & DS_MASK)) {  // DS  low (active) → wait for rising edge
            tight_loop_contents();
        }
        if (rw) {            // RWを再サンプリングせず、立下り時にキャプチャしたフラグを使用
            release_data_bus_fast();
        }
        dtack_high();     // DTACK high to acknowledge immediately
        if (exit_flag) {
            break;  // exit on Ctrl-\ from UART
        }
    }
    emu_flg = false;  // signal to main that we are exiting
}

/* One-char pushback so the shell line reader's CRLF
 * pair-mate peek never eats a typed-ahead character.
 * uart_task drains it first (a typed-ahead Ctrl-\ must
 * still halt the session). */
static int key_pushback = -1;

//
// --- UART Task (Core 0) ---
//
void uart_task(void) {
  printf("task UART start..\n\n");
  while (true) {
    // BASIC SYSTEM (SYSCTL exit request): stop the session
    // like Ctrl-\ does, but main returns to the shell prompt
    // instead of opening the halt menu.
    if (slotdev_exit_requested()) {
      exit_flag = true;
      break;
    }
    // 送信処理: (Z80 -> USB) Z80がデータを書き込んで Busy になったら実行
    if (!uart_tx_ready) {
      if (tud_cdc_connected() && tud_cdc_write_available() > 0) {
        putchar(uart_tx_data);
        uart_tx_ready = true; // 送信完了（readyに戻す）
      }
    }
    // 受信処理(US->Z80) RX Readyがfalseの場合のみ入力をチェック
    if (!uart_rx_ready) {
      // Drain the shell line reader's pushback first: a
      // typed-ahead Ctrl-\ swallowed by its CRLF peek must
      // still halt the session.
      int c;
      if (key_pushback >= 0) {
        c = key_pushback;
        key_pushback = -1;
      } else {
        c = getchar_timeout_us(0);
      }
      if (c != PICO_ERROR_TIMEOUT) {
        if (c == 0x1C) { // Ctrl-\で終了
          exit_flag = true;
          break;
        }
        uart_rx_data = (uint8_t)c;
        uart_rx_ready = true;
      }
    }
    sleep_us(500); // 500us待機（CPU負荷を下げるため）
  }
}



//
// --- Slot listing / boot-menu transfer / post-halt dump (core 0) ---
// Runs only while the CPU is held in RESET (boot menu) or after
// busemu has exited (post-halt), so slot state has no concurrent
// bus-path access.  Transfer format is the EMUC PC format:
//   <byte count decimal> <BSD sum hex> [name]
//   begin 644 <name>
//   <uuencode lines>
//   `
//   end
// Termination is by byte count; CR is skipped (LF/CRLF/CR all
// work).  tools/mkpayload.py produces and checks this format.
//

/* ---- Mini-shell (0.05): DOS prompt + file verbs ----
 * A DOS-style command line (A> / B> prompt, drive switch,
 * typed verbs) on core0 while the CPU is held in RESET,
 * the same no-concurrent-access invariant as the transfer
 * menu.  DIR rows are byte-identical to BASIC FILES rows
 * (the formatting lives in minishell.h and is host-tested).
 * SRAM: views/rows are stack-local (< 1KB) and the command
 * line buffer is 49 bytes on the stack; COPY is a direct
 * slot-to-slot memcpy (no staging).  The only new .bss is
 * the 1-byte key pushback below. */

static void build_views(ms_view_t *v) {
    for (uint32_t s = 0; s < SLOT_VALID; s++) {
        v[s].name = slot_name[s];
        v[s].name_len = slot_name_len[s];
        v[s].len = slot_wp[s];
        v[s].sum = slot_sum[s];
        v[s].writable = (s < SLOT_A_COUNT && slot_wp[s] < SLOT_SIZE);
    }
}

/* Print DIR rows for [lo, hi).  The free-slot count prints
 * only when the range covers the A: band (a B:-only listing
 * has no free slots to count). */
static void print_dir_range(uint32_t lo, uint32_t hi) {
    ms_view_t v[SLOT_TOTAL];
    build_views(v);
    char row[40];
    uint32_t shown = 0;
    for (uint32_t s = lo; s < hi; s++) {
        if (!ms_dir_visible(v, s, SLOT_A_COUNT)) continue;
        ms_format_dir_row(row, sizeof row, v, s);
        printf("%s\n", row);
        shown++;
    }
    if (lo < SLOT_A_COUNT) {
        printf("%u file(s)  %u slot(s) free\n",
               (unsigned)shown, (unsigned)ms_free_a_slots(v, SLOT_A_COUNT));
    } else {
        printf("%u file(s)\n", (unsigned)shown);
    }
}

static void print_dir_all(void) {
    print_dir_range(0, SLOT_VALID);
}

static int wait_key(void) {
    if (key_pushback >= 0) {
        int c = key_pushback;
        key_pushback = -1;
        return c;
    }
    int c;
    while ((c = getchar_timeout_us(0)) == PICO_ERROR_TIMEOUT) {
        tight_loop_contents();
    }
    return c;
}

/* Command line reader for the shell prompt: echo, BS/DEL
 * erase, CR/LF/CRLF ends (pair mate absorbed via pushback),
 * ESC/Ctrl-C aborts the line (returns false; the caller
 * reprompts).  Cap is the caller's buffer size (49 for the
 * 48-char command line: verb + two drive-prefixed names
 * fit).  An empty line is a valid answer (reprompt). */
static bool read_cmd_line(const char *prompt, char *buf, int cap) {
    printf("%s", prompt);
    int n = 0;
    while (true) {
        int c = wait_key();
        if (c == 0x1B || c == 0x03) {          /* ESC / Ctrl-C */
            printf("\n");
            return false;
        }
        if (c == '\r' || c == '\n') {
            /* Swallow the pair mate of a CRLF/LFCR ending;
             * anything else typed ahead goes to pushback. */
            int mate = (c == '\r') ? '\n' : '\r';
            int peek = getchar_timeout_us(0);
            if (peek != PICO_ERROR_TIMEOUT && peek != mate) {
                key_pushback = peek;
            }
            printf("\n");
            buf[n] = '\0';
            return true;
        }
        if (c == 0x08 || c == 0x7F) {
            if (n > 0) {
                n--;
                printf("\b \b");
            }
            continue;
        }
        if (c >= 0x20 && c < 0x7F && n < cap - 1) {
            buf[n++] = (char)c;
            putchar(c);
        }
    }
}

static bool confirm_yn(const char *what, const char *name) {
    printf("%s %s (Y/N)? ", what, name);
    int k = wait_key();
    if (k >= 0x20 && k < 0x7F) putchar(k);
    printf("\n");
    return k == 'y' || k == 'Y';
}

static const char *ms_err_msg(ms_err_t e) {
    switch (e) {
    case MS_NOT_FOUND:     return "File not found";
    case MS_INVALID:       return "Invalid file name";
    case MS_ACCESS_DENIED: return "Access denied";
    case MS_DUPLICATE:     return "Duplicate file name";
    case MS_NO_FREE:       return "No free slot";
    case MS_SELF_COPY:     return "File cannot be copied onto itself";
    case MS_TOO_BIG:       return "File too large";
    case MS_WRITE_PROTECT: return "Write protect error";
    default:               return "Error";
    }
}

/* Display name for confirmations: registered name or SLOTn. */
static void slot_disp_name(uint32_t s, char *buf, int cap) {
    if (slot_name_len[s] > 0) {
        snprintf(buf, (size_t)cap, "%s", slot_name[s]);
    } else {
        snprintf(buf, (size_t)cap, "SLOT%u", (unsigned)s);
    }
}

/* Parse one argument token into a spec; prints the error
 * and returns false on failure. */
static bool parse_arg_spec(const char *arg, ms_spec_t *sp) {
    ms_err_t e = ms_parse_spec(arg, sp);
    if (e != MS_OK) {
        printf("%s\n", ms_err_msg(e));
        return false;
    }
    return true;
}

/* DIR [drive: | file]: lists the current drive by default
 * (DOS-like); a drive-only argument overrides the drive; a
 * file argument lists that one file. */
static void verb_dir(const ms_cmd_t *cmd, int cur) {
    if (cmd->nargs == 0) {
        uint32_t lo, hi;
        ms_dir_range(cur, SLOT_A_COUNT, SLOT_VALID, &lo, &hi);
        print_dir_range(lo, hi);
        return;
    }
    ms_spec_t sp;
    if (!parse_arg_spec(cmd->arg1, &sp)) return;
    if (sp.drive_only) {
        uint32_t lo, hi;
        ms_dir_range(sp.drive, SLOT_A_COUNT, SLOT_VALID, &lo, &hi);
        print_dir_range(lo, hi);
        return;
    }
    ms_view_t v[SLOT_TOTAL];
    build_views(v);
    uint32_t slot;
    ms_err_t e = ms_resolve_read_cur(v, SLOT_VALID, SLOT_A_COUNT,
                                     &sp, cur, &slot);
    if (e != MS_OK) {
        printf("%s\n", ms_err_msg(e));
        return;
    }
    print_dir_range(slot, slot + 1);
}

static void verb_copy(const ms_cmd_t *cmd, int cur) {
    ms_view_t v[SLOT_TOTAL];
    build_views(v);
    ms_spec_t sp;
    if (!parse_arg_spec(cmd->arg1, &sp)) return;
    uint32_t src;
    ms_err_t e = ms_resolve_read_cur(v, SLOT_VALID, SLOT_A_COUNT,
                                     &sp, cur, &src);
    if (e != MS_OK) {
        printf("%s\n", ms_err_msg(e));
        return;
    }
    if (slot_wp[src] > SLOT_SIZE) {
        printf("%s\n", ms_err_msg(MS_TOO_BIG));
        return;
    }
    ms_spec_t dsp;
    const ms_spec_t *dsp_p = NULL;
    if (cmd->nargs >= 2) {
        if (!parse_arg_spec(cmd->arg2, &dsp)) return;
        dsp_p = &dsp;
    }
    const char *src_name = slot_name_len[src] ? slot_name[src] : "";
    uint32_t dst;
    char dst_name[MS_NAME_MAX + 1];
    bool overwrite;
    e = ms_resolve_copy_dest_cur(v, SLOT_VALID, SLOT_A_COUNT, dsp_p,
                                 cur, src, src_name, &dst, dst_name,
                                 &overwrite);
    if (e == MS_INVALID && !src_name[0]) {
        printf("Destination name required\n");
        return;
    }
    if (e != MS_OK) {
        printf("%s\n", ms_err_msg(e));
        return;
    }
    if (overwrite) {
        char disp[24];
        slot_disp_name(dst, disp, sizeof disp);
        if (!confirm_yn("Overwrite", disp)) return;
    }
    if (!slotdev_copy_to_a(dst, src, dst_name)) {
        printf("Error\n");
        return;
    }
    printf("1 file(s) copied\n");
}

static void verb_del(const ms_cmd_t *cmd, int cur) {
    ms_view_t v[SLOT_TOTAL];
    build_views(v);
    ms_spec_t sp;
    if (!parse_arg_spec(cmd->arg1, &sp)) return;
    ms_err_t e = ms_write_guard(&sp, cur);
    if (e != MS_OK) {
        printf("%s\n", ms_err_msg(e));
        return;
    }
    uint32_t slot;
    e = ms_resolve_read_cur(v, SLOT_VALID, SLOT_A_COUNT, &sp, cur, &slot);
    if (e != MS_OK) {
        printf("%s\n", ms_err_msg(e));
        return;
    }
    if (slot >= SLOT_A_COUNT) {
        printf("%s\n", ms_err_msg(MS_ACCESS_DENIED));
        return;
    }
    char disp[24];
    slot_disp_name(slot, disp, sizeof disp);
    if (!confirm_yn("Delete", disp)) return;
    slotdev_clear_a(slot);
    printf("1 file(s) deleted\n");
}

static void verb_ren(const ms_cmd_t *cmd, int cur) {
    ms_view_t v[SLOT_TOTAL];
    build_views(v);
    ms_spec_t sp;
    if (!parse_arg_spec(cmd->arg1, &sp)) return;
    uint32_t slot;
    ms_err_t e = ms_resolve_ren_target_cur(v, SLOT_VALID, SLOT_A_COUNT,
                                           &sp, cur, &slot);
    if (e != MS_OK) {
        printf("%s\n", ms_err_msg(e));
        return;
    }
    ms_spec_t nsp;
    if (!parse_arg_spec(cmd->arg2, &nsp)) return;
    if (nsp.has_slot || nsp.drive_only) {
        printf("%s\n", ms_err_msg(MS_INVALID));
        return;
    }
    if (nsp.drive == 2) {
        printf("%s\n", ms_err_msg(MS_ACCESS_DENIED));
        return;
    }
    if (ms_name_taken_a(v, SLOT_A_COUNT, nsp.name, slot)) {
        printf("%s\n", ms_err_msg(MS_DUPLICATE));
        return;
    }
    if (!slotdev_rename_a(slot, nsp.name)) {
        printf("Error\n");
        return;
    }
    printf("1 file(s) renamed\n");
}

static void verb_type(const ms_cmd_t *cmd, int cur) {
    ms_view_t v[SLOT_TOTAL];
    build_views(v);
    ms_spec_t sp;
    if (!parse_arg_spec(cmd->arg1, &sp)) return;
    uint32_t slot;
    ms_err_t e = ms_resolve_read_cur(v, SLOT_VALID, SLOT_A_COUNT,
                                     &sp, cur, &slot);
    if (e != MS_OK) {
        printf("%s\n", ms_err_msg(e));
        return;
    }
    uint32_t len = 0;
    const uint8_t *p = slotdev_data_ptr(slot, &len);
    if (!p) {
        printf("%s\n", ms_err_msg(MS_NOT_FOUND));
        return;
    }
    uint32_t lines = 0;
    for (uint32_t i = 0; i < len; i++) {
        putchar(p[i]);
        if (p[i] == '\n' && ++lines >= 23 && i + 1 < len) {
            printf("-- More --");
            int k = wait_key();
            printf("\r          \r");
            if (k == 0x1B || k == 0x03) return;
            lines = 0;
        }
    }
    if (len > 0 && p[len - 1] != '\n') printf("\n");
}

/* DUMP abort poll, checked between uuencode lines: ESC or
 * Ctrl-C aborts.  Any other typed-ahead key is stashed in
 * the pushback and polling stops, so a command typed during
 * the dump survives intact (the rest stays in the USB
 * buffer until the prompt reads it). */
static bool dump_abort_poll(void) {
    if (key_pushback >= 0) return false;
    int c = getchar_timeout_us(0);
    if (c == PICO_ERROR_TIMEOUT) return false;
    if (c == 0x1B || c == 0x03) return true;
    key_pushback = c;
    return false;
}

/* DUMP file (alias PUNCH): emit the slot's bytes as uuencode
 * text (paper-tape punch) for PC-side log capture:
 *   begin 644 <NAME>
 *   <uuencode lines, LF endings>
 *   `
 *   end
 * No paging.  Name resolution is TYPE's (bare names read
 * the current drive first, then the other; COMs dump too). */
static void verb_dump(const ms_cmd_t *cmd, int cur) {
    ms_view_t v[SLOT_TOTAL];
    build_views(v);
    ms_spec_t sp;
    if (!parse_arg_spec(cmd->arg1, &sp)) return;
    uint32_t slot;
    ms_err_t e = ms_resolve_read_cur(v, SLOT_VALID, SLOT_A_COUNT,
                                     &sp, cur, &slot);
    if (e != MS_OK) {
        printf("%s\n", ms_err_msg(e));
        return;
    }
    uint32_t len = 0;
    const uint8_t *p = slotdev_data_ptr(slot, &len);
    if (!p) {
        printf("%s\n", ms_err_msg(MS_NOT_FOUND));
        return;
    }
    char disp[24];
    slot_disp_name(slot, disp, sizeof disp);
    printf("begin 644 %s\n", disp);
    char line[62];
    for (uint32_t i = 0; i < len; i += 45u) {
        if (dump_abort_poll()) {
            printf("\nDUMP aborted\n");
            return;
        }
        uint32_t chunk = len - i;
        if (chunk > 45u) chunk = 45u;
        ms_uu_encode_line(p + i, chunk, line);
        printf("%s\n", line);
    }
    printf("`\nend\n");
}

static void print_help(void) {
    printf("DIR [A:|B:|file]    list files (current drive by default)\n");
    printf("COPY src [dst]      copy a file to A: (dst omitted = same name)\n");
    printf("DEL file            delete an A: file\n");
    printf("REN old new         rename an A: file\n");
    printf("TYPE file           display a file\n");
    printf("DUMP file           punch a file as uuencode text (alias PUNCH)\n");
    printf("BASIC               start MS-BASIC 68K R2.12a-64KB\n");
    printf("EHBASIC             start EhBASIC\n");
    printf("TRANSFER [slot]     receive a payload into an A: slot (0-3)\n");
    printf("A: / B:             switch the current drive\n");
    printf("HELP                this list\n");
    printf("A NAME.COM file runs by name: MSBASIC, B:MSBASIC or\n");
    printf("MSBASIC.COM all start it. Inside BASIC, SYSTEM returns\n");
    printf("to this prompt. Names: NAME, A:NAME, B:NAME, slot number.\n");
    printf("Bare names read the current drive first, then the other\n");
    printf("drive. Writes go to A: only; a bare write name at B> is a\n");
    printf("write-protect error.\n");
}

/* Read one line (CR/LF terminated, CR skipped).  Returns false
 * on 30 s of silence.  The line is NUL-terminated without the
 * terminator. */
static bool read_line(char *buf, int cap) {
    int n = 0;
    int idle = 0;
    while (true) {
        int c = getchar_timeout_us(10000);
        if (c == PICO_ERROR_TIMEOUT) {
            if (++idle > 3000) return false;   /* ~30 s */
            continue;
        }
        idle = 0;
        if (c == '\r' || c == '\n') {
            if (n == 0) continue;              /* skip blank lines */
            buf[n] = '\0';
            return true;
        }
        if (n < cap - 1) buf[n++] = (char)c;
    }
}

static bool name_valid(const char *s) {
    uint32_t n = 0;
    for (; s[n]; n++) {
        char c = s[n];
        bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                  (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        if (!ok) return false;
    }
    return n >= 1 && n <= SLOT_NAME_MAX;
}

static int uu_dec(char c) {
    return (c == '`' || c == ' ') ? 0 : (c - 32) & 63;
}

/* Decode one uuencode line into out (at most `want` bytes).
 * Returns the byte count decoded (0 for the "`" terminator). */
static uint32_t uu_decode_line(const char *line, uint8_t *out, uint32_t want) {
    int cnt = uu_dec(line[0]);
    if (cnt <= 0) return 0;
    uint32_t n = 0;
    const char *p = line + 1;
    while (p[0] && p[1] && p[2] && p[3] && n < (uint32_t)cnt && n < want) {
        int a = uu_dec(p[0]), b = uu_dec(p[1]);
        int c = uu_dec(p[2]), d = uu_dec(p[3]);
        uint8_t g[3] = { (uint8_t)((a << 2) | (b >> 4)),
                         (uint8_t)(((b & 15) << 4) | (c >> 2)),
                         (uint8_t)(((c & 3) << 6) | d) };
        for (int i = 0; i < 3 && n < (uint32_t)cnt && n < want; i++) {
            out[n++] = g[i];
        }
        p += 4;
    }
    return n;
}

static void transfer_to(uint32_t slot) {
    printf("Send payload now (header + uuencode; 30s silence aborts):\n");

    char line[128];
    /* Header: skip ';' comment lines, then "<count> <sumhex> [name]". */
    unsigned long count = 0;
    unsigned long want_sum = 0;
    char hdr_name[32] = "";
    bool have_hdr = false;
    while (read_line(line, sizeof line)) {
        if (line[0] == ';') continue;
        char *end;
        count = strtoul(line, &end, 10);
        if (end == line) continue;
        want_sum = strtoul(end, &end, 16);
        while (*end == ' ') end++;
        if (*end) {
            strncpy(hdr_name, end, sizeof hdr_name - 1);
            hdr_name[sizeof hdr_name - 1] = '\0';
            char *sp = strchr(hdr_name, ' ');
            if (sp) *sp = '\0';
        }
        have_hdr = true;
        break;
    }
    if (!have_hdr) {
        printf("NG: no header (timeout)\n");
        return;
    }
    if (count == 0 || count > SLOT_SIZE) {
        printf("NG: byte count %lu out of range (1..%u)\n",
               count, (unsigned)SLOT_SIZE);
        return;
    }
    /* begin line */
    char begin_name[32] = "";
    bool have_begin = false;
    while (read_line(line, sizeof line)) {
        if (strncmp(line, "begin ", 6) == 0) {
            const char *p = line + 6;
            while (*p && *p != ' ') p++;        /* skip mode */
            while (*p == ' ') p++;
            strncpy(begin_name, p, sizeof begin_name - 1);
            begin_name[sizeof begin_name - 1] = '\0';
            have_begin = true;
            break;
        }
    }
    if (!have_begin) {
        printf("NG: no begin line (timeout)\n");
        return;
    }
    /* uu body, terminated by byte count; decoded in place
     * into the slot (no 32KB staging buffer in SRAM). */
    uint32_t got = 0;
    while (got < count) {
        if (!read_line(line, sizeof line)) {
            printf("\nNG: timeout at %lu/%lu bytes\n",
                   (unsigned long)got, count);
            slotdev_clear_a(slot);
            return;
        }
        if (strcmp(line, "end") == 0) break;
        got += uu_decode_line(line, slot_data[slot] + got,
                              (uint32_t)count - got);
        if ((got & 0x1FFFu) == 0 && got > 0) {
            printf("  %lu/%lu\n", (unsigned long)got, count);
        }
    }
    uint16_t sum = 0;
    for (uint32_t i = 0; i < got; i++) {
        sum = slot_bsd_update(sum, slot_data[slot][i]);
    }
    if (got != count || sum != (uint16_t)want_sum) {
        printf("NG: got %lu bytes sum %04X (header %lu %04lX); slot cleared\n",
               (unsigned long)got, sum, count, want_sum);
        slotdev_clear_a(slot);
        return;
    }
    const char *name = hdr_name[0] ? hdr_name : begin_name;
    if (!name_valid(name)) {
        printf("warning: name \"%s\" invalid, stored unnamed\n", name);
        name = NULL;
    }
    slotdev_commit_a(slot, got, name);
    printf("OK: A: slot %u <- %s (%lu bytes, sum %04X)\n",
           (unsigned)slot, name ? name : "(unnamed)",
           (unsigned long)got, sum);
}

/* TRANSFER [slot]: receive a payload into an A: slot.
 * Without an argument the slot is prompted for, as the old
 * T key did. */
static void verb_transfer(const ms_cmd_t *cmd) {
    uint32_t slot;
    if (cmd->nargs >= 1) {
        if (cmd->arg1[0] < '0' || cmd->arg1[0] > '3' || cmd->arg1[1]) {
            printf("Invalid slot (0-3)\n");
            return;
        }
        slot = (uint32_t)(cmd->arg1[0] - '0');
    } else {
        printf("Transfer into A: slot (0-3, ESC = abort): ");
        int k = wait_key();
        if (k < '0' || k > '3') {
            printf("aborted\n");
            return;
        }
        slot = (uint32_t)(k - '0');
        printf("%u\n", (unsigned)slot);
    }
    transfer_to(slot);
}

static void dump_slot(uint32_t s) {
    const char *name = slot_name_len[s] ? slot_name[s] : "file";
    printf("%lu %04X %s\n", (unsigned long)slot_wp[s], slot_sum[s], name);
    printf("begin 644 %s\n", name);
    char line[62];
    for (uint32_t i = 0; i < slot_wp[s]; i += 45u) {
        uint32_t chunk = slot_wp[s] - i;
        if (chunk > 45u) chunk = 45u;
        ms_uu_encode_line(slot_data[s] + i, chunk, line);
        printf("%s\n", line);
    }
    printf("`\nend\n");
}

/* Post-halt menu (after Ctrl-\): dump A: slots for PC-side
 * verification, list slots, or soft-return to the shell
 * prompt (current drive resets to A:). */
static void halt_menu(void) {
    printf("\nHalted. [0-3] dump A: slot  [L] list slots  [R] return to shell\n");
    while (true) {
        int k = wait_key();
        if (k >= '0' && k <= '3') {
            dump_slot((uint32_t)(k - '0'));
            printf("[0-3] dump  [L] list  [R] return to shell\n");
        } else if (k == 'l' || k == 'L') {
            print_dir_all();
        } else if (k == 'r' || k == 'R') {
            /* Soft return to the boot menu, not a chip reset:
             * a watchdog/AIRCR reboot re-enumerates USB CDC, so
             * the host terminal loses the COM port and the
             * board looks dead (2026-12-11 smoke).  Returning
             * to main's session loop keeps USB alive and
             * preserves A: slot contents. */
            printf("Returning to shell..\n");
            return;
        }
    }
}

int main() {
    // === Overclock setup (change TARGET_SYS_CLK_KHZ above to switch easily) ===
    uint32_t target_khz = TARGET_SYS_CLK_KHZ;

    // Select safe voltage based on target frequency
    if (target_khz <= 200000) {
        vreg_set_voltage(VREG_VOLTAGE_1_15);
    } else if (target_khz <= 250000) {
        vreg_set_voltage(VREG_VOLTAGE_1_25);
    } else {
        vreg_set_voltage(VREG_VOLTAGE_1_30);
    }

    sleep_ms(5);  // wait for voltage to stabilize

    bool clock_ok = set_sys_clock_khz(target_khz, true);

    stdio_init_all();
    sleep_ms(2000);

    printf("EMUZ80_RP2040 MEZ68008 - 0.09\n");
    if (clock_ok) {
        printf("sysclk %0.3fMHz\n", target_khz / 1000.0f);
    } else {
        printf("Failed to set %0.3fMHz clock\n", target_khz / 1000.0f);
    }

    // Address bus: GP0-15 inputs with pull-down
    for (int i = 0; i < 16; i++) {
        gpio_init(ADDR_BASE + i);
        gpio_pull_down(ADDR_BASE + i);
        gpio_set_dir(ADDR_BASE + i, GPIO_IN);
    }

    // Data bus: GP16-23 inputs with pull-down (bidirectional)
    for (int i = 0; i < 8; i++) {
        gpio_init(DATA_BASE + i);
        gpio_pull_down(DATA_BASE + i);
        gpio_set_dir(DATA_BASE + i, GPIO_IN);
    }
    // Make sure data bus is input from SIO perspective
    sio_hw->gpio_oe_clr = DATA_MASK;

    gpio_init(AS_PIN);
    gpio_pull_up(AS_PIN);
    gpio_set_dir(AS_PIN, GPIO_IN);

    gpio_init(RW_PIN);
    gpio_pull_up(RW_PIN);
    gpio_set_dir(RW_PIN, GPIO_IN);

    gpio_init(DS_PIN);
    gpio_pull_up(DS_PIN);
    gpio_set_dir(DS_PIN, GPIO_IN);

    gpio_init(DTACK_PIN);
    gpio_put(DTACK_PIN, 1);  // DTACK初期値はHIGH
    gpio_set_dir(DTACK_PIN, GPIO_OUT);

    // RESET (open-drain style): start asserted
    gpio_init(RESET_PIN);
    gpio_put(RESET_PIN, 0);
    gpio_set_dir(RESET_PIN, GPIO_OUT);
    printf("RESET-ON\n");


    // スロット装置初期化 (B: カタログ表を SRAM へ)
    slotdev_init();

    // Session loop: boot menu -> run -> halt menu -> (R) back
    // to the boot menu without a chip reset, so USB CDC stays
    // enumerated and A: slot contents survive.  The 68008 is
    // held in RESET with its clock stopped while the menu and
    // the halt menu run, exactly as at cold boot.
    bool first_session = true;
    while (true) {
        // Hold the 68008 in RESET (open-drain style)
        gpio_put(RESET_PIN, 0);
        gpio_set_dir(RESET_PIN, GPIO_OUT);
        slotdev_session_reset();
        // No slot listing at startup (Kyo, 2026-12-11);
        // the L key still lists on demand.

        // DOS プロンプト (A> / B>) のミニシェル。BASIC /
        // EHBASIC 動詞で起動し、ファイル管理動詞は RESET
        // 保持のまま core0 で実行する。ソフト復帰 (停止
        // メニュー R) ではカレントドライブは A: に戻る。
        /* Launch selection: kind 0 = MS-BASIC image, 1 =
         * EhBASIC image, 2 = a NAME.COM slot's bytes (DOS
         * launch by name; any resolved .COM runs, so a
         * non-image file can crash the CPU -- the halt
         * menu is the recovery). */
        int launch_kind = 0;
        const uint8_t *launch_data = NULL;
        uint32_t launch_len = 0;
        uint16_t launch_sum = 0;
        char launch_name[24] = "";
        bool chosen = false;
        int cur_drive = 1;
        while (!chosen) {
            char line[49];
            if (!read_cmd_line(cur_drive == 2 ? "B>" : "A>",
                               line, sizeof line)) {
                continue;   /* ESC / Ctrl-C: reprompt */
            }
            ms_cmd_t cmd;
            ms_parse_cmd(line, &cmd);
            if (cmd.arg_too_long) {
                printf("%s\n", ms_err_msg(MS_INVALID));
                continue;
            }
            switch (cmd.verb) {
            case MS_V_NONE:
                break;
            case MS_V_DRIVESW:
                cur_drive = cmd.drive;
                break;
            case MS_V_DIR:
                if (cmd.nargs > 1) printf("Too many parameters\n");
                else verb_dir(&cmd, cur_drive);
                break;
            case MS_V_COPY:
                if (cmd.nargs < 1) printf("Required parameter missing\n");
                else if (cmd.nargs > 2) printf("Too many parameters\n");
                else verb_copy(&cmd, cur_drive);
                break;
            case MS_V_DEL:
                if (cmd.nargs < 1) printf("Required parameter missing\n");
                else if (cmd.nargs > 1) printf("Too many parameters\n");
                else verb_del(&cmd, cur_drive);
                break;
            case MS_V_REN:
                if (cmd.nargs < 2) printf("Required parameter missing\n");
                else if (cmd.nargs > 2) printf("Too many parameters\n");
                else verb_ren(&cmd, cur_drive);
                break;
            case MS_V_TYPE:
                if (cmd.nargs < 1) printf("Required parameter missing\n");
                else if (cmd.nargs > 1) printf("Too many parameters\n");
                else verb_type(&cmd, cur_drive);
                break;
            case MS_V_HELP:
                print_help();
                break;
            case MS_V_DUMP:
                if (cmd.nargs < 1) printf("Required parameter missing\n");
                else if (cmd.nargs > 1) printf("Too many parameters\n");
                else verb_dump(&cmd, cur_drive);
                break;
            case MS_V_BASIC:
                launch_kind = 0;
                chosen = true;
                break;
            case MS_V_EHBASIC:
                launch_kind = 1;
                chosen = true;
                break;
            case MS_V_TRANSFER:
                if (cmd.nargs > 1) printf("Too many parameters\n");
                else verb_transfer(&cmd);
                break;
            case MS_V_UNKNOWN: {
                /* DOS fallback: NAME / B:NAME / NAME.COM
                 * launches the resolved .COM slot's bytes.
                 * Arguments are a Bad command (no command
                 * tail in this subset). */
                uint32_t pslot;
                ms_view_t v[SLOT_TOTAL];
                build_views(v);
                bool launched = false;
                if (cmd.nargs == 0 && !cmd.verb_too_long &&
                    ms_resolve_program(v, SLOT_VALID, SLOT_A_COUNT,
                                       cmd.verb_tok, cur_drive,
                                       &pslot) == MS_OK) {
                    uint32_t plen = 0;
                    const uint8_t *pp = slotdev_data_ptr(pslot, &plen);
                    if (pp && plen <= MEMORY_SIZE) {
                        launch_kind = 2;
                        launch_data = pp;
                        launch_len = plen;
                        launch_sum = slot_sum[pslot];
                        slot_disp_name(pslot, launch_name,
                                       sizeof launch_name);
                        chosen = true;
                        launched = true;
                    }
                }
                if (!launched) printf("Bad command or file name\n");
                break;
            }
            default:
                printf("Bad command or file name\n");
                break;
            }
        }
        // Start CLK via PWM on GP29 (自動計算で周波数設定)
        printf("CLK-ON\n");
        gpio_set_function(CLK_PIN, GPIO_FUNC_PWM);
        uint slice_num = pwm_gpio_to_slice_num(CLK_PIN);
        uint chan = pwm_gpio_to_channel(CLK_PIN);

    //   float desired_freq = 16000000.0f;    // NG 16MHz
    //   float desired_freq = 15000000.0f;    // NG 15MHz
    //   float desired_freq = 14000000.0f;    // 14MHz
    //   float desired_freq = 12000000.0f;    // 12MHz
       float desired_freq = 10000000.0f;    // 10MHz
    //   float desired_freq = 8000000.0f;    // 8MHz
    //   float desired_freq = 6000000.0f;    // 8MHz
       float desired_freq = 10000000.0f;    // 10MHz
 
       pwm_set_frequency(slice_num, chan, desired_freq);
        sleep_ms(200);

        printf("ROM emulator start - core1\n");
        if (!first_session) {
            // core1 returned from busemu last session; reset
            // it before relaunching.
            multicore_reset_core1();
        }
        first_session = false;
        multicore_launch_core1(busemu);
        emu_flg = true;

        // Load the selected program into simulated memory.
        // Clear first so a soft-returned session sees the
        // same zeroed RAM as a cold boot.
        memset(memory, 0, MEMORY_SIZE);
        if (launch_kind == 0) {
            load_to_memory(memory, MSBASIC68K, msbasic68k_size, 0x0000);
            printf("MS-BASIC 68K R2.12a-64KB loaded to memory (size=%d bytes, sum=%u)\n",
                   msbasic68k_size, (unsigned)MSBASIC68K_BSD_SUM);
        } else if (launch_kind == 1) {
            load_to_memory(memory, EhBASIC, ehbasic_size, 0x0000);
            printf("EhBASIC loaded to memory (size=%d bytes)\n", ehbasic_size);
        } else {
            load_to_memory(memory, launch_data, launch_len, 0x0000);
            printf("%s loaded to memory (size=%u bytes, sum=%04X)\n",
                   launch_name, (unsigned)launch_len, launch_sum);
        }

        printf("RESET-OFF\n");
        printf("Start..\n");
        // Release reset
        gpio_set_dir(RESET_PIN, GPIO_IN);   // RESET-OFF (open-drain style)
        uart_task();  // Start UART task on core 0

        pwm_set_enabled(slice_num, false);

        printf("\nStopped.\n");
        // busemu の終了を待ってからスロットを触る (競合回避)
        for (int i = 0; i < 200 && emu_flg; i++) {
            sleep_ms(10);
        }
        if (slotdev_exit_requested()) {
            // BASIC SYSTEM: skip the halt menu and return
            // straight to the shell prompt (the loop top
            // resets the session and the drive to A:; A:
            // contents are preserved).
            printf("SYSTEM: returning to shell..\n");
        } else {
            halt_menu();  // R returns here; loop back to the shell
        }
    }
}
