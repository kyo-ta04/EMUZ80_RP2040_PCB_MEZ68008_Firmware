/*
 * slotdev.h - MEZ68008 slot device ($E010-$E01B), Step 5 (0.04).
 *
 * EMUC tape-block mirror semantics (SPEC.md section 1.1-2 of the
 * msbasic-68k tree; recon redesign-r28-64k-step5-recon-2026-12-11
 * section 2.1).  Byte registers on the 68008 bus:
 *
 *   $E010 DAT      R: byte at RP, RP++ (RP>=len: 0, RP unmoved)
 *                  W: byte at WP, WP++, incremental BSD sum
 *                     (B: band / full: ignored + error bit)
 *   $E011 STA      R: bit0 data (RP<len), bit1 writable,
 *                     bit2 B: band, bit3 error
 *   $E012 SLT      W: select slot (error cleared first; invalid
 *                     select sets bit3, selection unchanged;
 *                     select does not rewind)
 *   $E013 CMD      W: 1=rewind RP=0, 2=new WP=RP=sum=0
 *                     (B: band: error).  Others ignored.
 *                     Write clears error first.
 *   $E014-16 LEN0-2 R: selected slot length, 3-byte LE
 *   $E017 NAMEDAT  R: next name byte (0 when exhausted)
 *                  W: append name byte (uppercased, max 16)
 *   $E018 NAMECMD  W: 0 clear buffer, 1 finish register,
 *                     3 clear slot name, 4 read slot name
 *                     (NAMESTAT=name length), 5 BSD sum to
 *                     SUMLO/SUMHI, 6 begin register (direct
 *                     NAMEDAT writes into the slot name, name
 *                     length reset first).  3/6 on B: -> $FF.
 *                  R: NAMESTAT (CMD4: name length; else 0/$FF)
 *   $E019 SUMLO    R: BSD sum low  (after CMD5)
 *   $E01A SUMHI    R: BSD sum high (after CMD5)
 *   $E01B SYSCTL   W: 2 = exit request (BASIC SYSTEM): sets
 *                     the exit flag core0 polls; the session
 *                     stops and the shell prompt returns.
 *                     Other values ignored.  R: 0.
 *
 * Geometry (ruling 3): A: slots 0-3 x 32KB SRAM (volatile),
 * B: catalog slots 4-35 (max 32, read-only, baked flash_catalog.h).
 * RP/WP are per-slot persistent; there is no CLOSE command
 * (byte-wise write-through, as on EMUC).
 *
 * Deliberate deviation (ruling 7): while bit3 (error) is set,
 * CMD4 returns name length 0 and NAMEDAT reads fall back to an
 * empty buffer, so a stale selection can never false-match a
 * name.  BASIC cost 0 bytes.
 *
 * Bus-cycle discipline: every accessor is O(1).  Length, sum and
 * name are answered from SRAM tables settled at CMD/init time;
 * the BSD sum is maintained incrementally on DATA writes, so
 * CMD5 is a table read, never a scan.  Name->slot lookup stays
 * on the BASIC side (CMD4 scan), as on EMUC.
 *
 * Concurrency: slot state is touched by core1 (busemu) while the
 * CPU runs, and by core0 (boot-menu transfer / post-halt dump)
 * only while the CPU is held in RESET or busemu has exited.
 * No concurrent access by construction.
 *
 * SRAM accounting (RP2040 main SRAM 256KB + 4KBx2 scratch):
 *   memory[65536]        64KB  (main .c)
 *   slot_data[4][32768] 128KB  (this file)
 *   slot tables          ~2KB  (rp/wp/sum/name/name_len + chan)
 *   SDK/TinyUSB/stacks  20-40KB (confirm in build .map)
 * First 0.04 link FAILED: RAM overflowed by 77304 bytes
 * (.bss VMA 20031140-200525f7).  Cause: memory[] carried
 * aligned(65536) from 0.03, wasting up to 64KB of section
 * alignment padding that 0.03's empty RAM hid.  busemu
 * indexes mem[adrs] via a base register, so the alignment
 * bought nothing; it is now aligned(4).  If the link still
 * overflows, read the .map section sizes before shrinking
 * slots: fallback SLOT_SIZE 24576 (4x24KB, saves 32KB) or
 * 16384 (4x16KB, saves 64KB) are device-side-only changes
 * (BASIC geometry is slot-count based); the cost is silent
 * truncation of keyword-dense SAVEs above the slot size
 * (recon section 5: realistic max ~13.3KB, pathological
 * ~32.0KB).
 */

#ifndef SLOTDEV_H
#define SLOTDEV_H

#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "flash_catalog.h"  /* generated: FLASH_CATALOG_COUNT etc. */

#define SLOT_BASE      0xE010u
#define SLOT_A_COUNT   4u            /* A: SRAM slots 0-3 */
#define SLOT_SIZE      32768u        /* bytes per A: slot */
#define SLOT_CAT_MAX   32u           /* B: catalog capacity */
#define SLOT_TOTAL     (SLOT_A_COUNT + SLOT_CAT_MAX)   /* 36 */
#define SLOT_VALID     (SLOT_A_COUNT + FLASH_CATALOG_COUNT)
#define SLOT_NAME_MAX  16u

/* A: slot storage (SRAM, volatile). */
static uint8_t slot_data[SLOT_A_COUNT][SLOT_SIZE];

static uint32_t slot_rp[SLOT_TOTAL];
static uint32_t slot_wp[SLOT_TOTAL];   /* B: band: catalog len */
static uint16_t slot_sum[SLOT_TOTAL];  /* incremental BSD sum */
static char     slot_name[SLOT_TOTAL][SLOT_NAME_MAX + 1];
static uint32_t slot_name_len[SLOT_TOTAL];

static uint32_t slot_sel;
static bool     slot_error;

/* SYSCTL exit request (BASIC SYSTEM writes 2): set on the
 * bus path (core1), polled by core0's session wait loop,
 * cleared by slotdev_session_reset.  Volatile: the two
 * cores share it without a lock (single writer, single
 * reader, monotone within a session). */
static volatile bool slot_exit_req;

static inline bool slotdev_exit_requested(void) {
    return slot_exit_req;
}

static inline void slotdev_exit_clear(void) {
    slot_exit_req = false;
}

/* Name channel state. */
static char     name_buf[SLOT_NAME_MAX + 1];
static uint32_t name_len;       /* bytes in name_buf */
static uint32_t name_rp;        /* NAMEDAT read cursor */
static uint8_t  name_stat;      /* NAMESTAT */
static uint16_t name_sum;       /* CMD5 result */
static bool     name_direct;    /* NAMEDAT W -> slot name */
static bool     name_from_slot; /* NAMEDAT R <- slot name */

static inline uint16_t slot_bsd_update(uint16_t s, uint8_t b) {
    return (uint16_t)((s >> 1) + ((s & 1u) << 15) + b);
}

static inline bool slot_is_cat(void) {
    return slot_sel >= SLOT_A_COUNT;
}

/* Reset the device session state (selection, cursors, name
 * channel) for a new BASIC run, preserving A: slot contents
 * and the B: catalog tables.  Used by the halt-menu R soft
 * return: the next run starts from a clean device state while
 * A: files survive the trip back to the boot menu. */
static void slotdev_session_reset(void) {
    slot_sel = 0;
    slot_error = false;
    slot_exit_req = false;
    for (uint32_t s = 0; s < SLOT_TOTAL; s++) {
        slot_rp[s] = 0;
    }
    name_buf[0] = '\0';
    name_len = 0;
    name_rp = 0;
    name_stat = 0;
    name_sum = 0;
    name_direct = false;
    name_from_slot = false;
}

/* Copy catalog metadata into the SRAM tables.  Called once from
 * core0 before busemu starts; the bus path never walks the
 * catalog table itself. */
static void slotdev_init(void) {
    for (uint32_t i = 0; i < FLASH_CATALOG_COUNT; i++) {
        uint32_t s = SLOT_A_COUNT + i;
        slot_wp[s] = flash_catalog[i].len;
        slot_sum[s] = flash_catalog[i].sum;
        uint32_t n = 0;
        while (flash_catalog[i].name[n] && n < SLOT_NAME_MAX) {
            slot_name[s][n] = flash_catalog[i].name[n];
            n++;
        }
        slot_name[s][n] = '\0';
        slot_name_len[s] = n;
    }
}

static inline uint8_t slotdev_status(void) {
    uint8_t r = 0;
    if (slot_rp[slot_sel] < slot_wp[slot_sel]) r |= 0x01u;
    if (!slot_is_cat() && slot_wp[slot_sel] < SLOT_SIZE) r |= 0x02u;
    if (slot_is_cat()) r |= 0x04u;
    if (slot_error) r |= 0x08u;
    return r;
}

static inline uint8_t slotdev_read_data(void) {
    uint32_t rp = slot_rp[slot_sel];
    if (rp >= slot_wp[slot_sel]) return 0;   /* EOF: RP unmoved */
    uint8_t v = slot_is_cat()
        ? flash_catalog[slot_sel - SLOT_A_COUNT].data[rp]
        : slot_data[slot_sel][rp];
    slot_rp[slot_sel] = rp + 1;
    return v;
}

static inline void slotdev_write_data(uint8_t v) {
    if (slot_is_cat()) { slot_error = true; return; }
    uint32_t wp = slot_wp[slot_sel];
    if (wp >= SLOT_SIZE) { slot_error = true; return; }
    slot_data[slot_sel][wp] = v;
    slot_wp[slot_sel] = wp + 1;
    slot_sum[slot_sel] = slot_bsd_update(slot_sum[slot_sel], v);
}

static inline void slotdev_select(uint8_t v) {
    slot_error = false;                 /* error cleared first */
    if (v < SLOT_VALID) slot_sel = v;   /* no rewind */
    else slot_error = true;             /* selection unchanged */
}

static inline void slotdev_command(uint8_t v) {
    slot_error = false;                 /* error cleared first */
    if (v == 1u) {
        slot_rp[slot_sel] = 0;
    } else if (v == 2u) {
        if (slot_is_cat()) {
            slot_error = true;
        } else {
            slot_wp[slot_sel] = 0;
            slot_rp[slot_sel] = 0;
            slot_sum[slot_sel] = 0;
        }
    }
    /* other values ignored */
}

static inline uint8_t slotdev_namedat_read(void) {
    if (name_from_slot) {
        if (name_rp >= slot_name_len[slot_sel]) return 0;
        return (uint8_t)slot_name[slot_sel][name_rp++];
    }
    if (name_rp >= name_len) return 0;
    return (uint8_t)name_buf[name_rp++];
}

static inline void slotdev_namedat_write(uint8_t v) {
    if (v >= 'a' && v <= 'z') v = (uint8_t)(v - 'a' + 'A');
    /* Catalog band: direct writes must not touch the catalog
     * name; they fall through to the name buffer (EMUC mirror). */
    if (name_direct && !slot_is_cat()) {
        uint32_t n = slot_name_len[slot_sel];
        if (n < SLOT_NAME_MAX) {
            slot_name[slot_sel][n] = (char)v;
            slot_name[slot_sel][n + 1] = '\0';
            slot_name_len[slot_sel] = n + 1;
        }
    } else if (name_len < SLOT_NAME_MAX) {
        name_buf[name_len++] = (char)v;
        name_buf[name_len] = '\0';
    }
}

static inline void slotdev_name_command(uint8_t v) {
    switch (v) {
    case 0:                     /* clear buffer */
        name_len = 0;
        name_rp = 0;
        name_buf[0] = '\0';
        name_direct = false;
        name_from_slot = false;
        name_stat = 0;
        break;
    case 1:                     /* finish register */
        name_direct = false;
        name_stat = 0;
        break;
    case 3:                     /* clear selected slot's name */
        if (slot_is_cat()) { name_stat = 0xFF; break; }
        slot_name[slot_sel][0] = '\0';
        slot_name_len[slot_sel] = 0;
        name_stat = 0;
        break;
    case 4:                     /* read selected slot's name */
        name_rp = 0;
        if (slot_error) {
            /* Ruling 7 deviation: never leak a stale name. */
            name_from_slot = false;
            name_len = 0;
            name_buf[0] = '\0';
            name_stat = 0;
        } else {
            name_from_slot = true;
            name_stat = (uint8_t)slot_name_len[slot_sel];
        }
        break;
    case 5:                     /* BSD sum (incremental table) */
        name_sum = slot_sum[slot_sel];
        name_stat = 0;
        break;
    case 6:                     /* begin register (direct) */
        if (slot_is_cat()) { name_stat = 0xFF; break; }
        slot_name[slot_sel][0] = '\0';
        slot_name_len[slot_sel] = 0;
        name_direct = true;
        name_stat = 0;
        break;
    default:
        name_stat = 0xFF;
        break;
    }
}

/* Bus-path dispatch.  off = adrs - SLOT_BASE (0..11). */
static inline uint8_t slotdev_read(uint32_t off) {
    switch (off) {
    case 0: return slotdev_read_data();
    case 1: return slotdev_status();
    case 4: return (uint8_t)(slot_wp[slot_sel] & 0xFFu);
    case 5: return (uint8_t)((slot_wp[slot_sel] >> 8) & 0xFFu);
    case 6: return (uint8_t)((slot_wp[slot_sel] >> 16) & 0xFFu);
    case 7: return slotdev_namedat_read();
    case 8: return name_stat;
    case 9: return (uint8_t)(name_sum & 0xFFu);
    case 10: return (uint8_t)(name_sum >> 8);
    default: return 0;          /* SLT/CMD/SYSCTL read as 0 */
    }
}

static inline void slotdev_write(uint32_t off, uint8_t v) {
    switch (off) {
    case 0: slotdev_write_data(v); break;
    case 2: slotdev_select(v); break;
    case 3: slotdev_command(v); break;
    case 7: slotdev_namedat_write(v); break;
    case 8: slotdev_name_command(v); break;
    case 11:                    /* SYSCTL: 2 = exit request */
        if (v == 2u) slot_exit_req = true;
        break;
    default: break;             /* STA/LEN/SUM ignored */
    }
}

/* ---- core0-side helpers (menu transfer / dump; CPU stopped) ---- */

/* Store a received master into A: slot `s` (0..3).  Returns
 * false if the slot index or length is out of range.  The name
 * is validated/uppercased by the caller. */
static bool __attribute__((unused)) slotdev_store_a(uint32_t s, const uint8_t *data,
                           uint32_t len, const char *name) {
    if (s >= SLOT_A_COUNT || len > SLOT_SIZE) return false;
    memcpy(slot_data[s], data, len);
    slot_wp[s] = len;
    slot_rp[s] = 0;
    uint16_t sum = 0;
    for (uint32_t i = 0; i < len; i++) sum = slot_bsd_update(sum, data[i]);
    slot_sum[s] = sum;
    uint32_t n = 0;
    if (name) {
        while (name[n] && n < SLOT_NAME_MAX) {
            char c = name[n];
            if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
            slot_name[s][n] = c;
            n++;
        }
    }
    slot_name[s][n] = '\0';
    slot_name_len[s] = n;
    return true;
}

/* Commit bytes already decoded directly into slot_data[s]
 * (boot-menu transfer decodes in place to save a 32KB staging
 * buffer).  Sets WP/RP/sum/name from the slot contents. */
static bool slotdev_commit_a(uint32_t s, uint32_t len, const char *name) {
    if (s >= SLOT_A_COUNT || len > SLOT_SIZE) return false;
    slot_wp[s] = len;
    slot_rp[s] = 0;
    uint16_t sum = 0;
    for (uint32_t i = 0; i < len; i++) sum = slot_bsd_update(sum, slot_data[s][i]);
    slot_sum[s] = sum;
    uint32_t n = 0;
    if (name) {
        while (name[n] && n < SLOT_NAME_MAX) {
            char c = name[n];
            if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
            slot_name[s][n] = c;
            n++;
        }
    }
    slot_name[s][n] = '\0';
    slot_name_len[s] = n;
    return true;
}

static void slotdev_clear_a(uint32_t s) {
    if (s >= SLOT_A_COUNT) return;
    slot_wp[s] = 0;
    slot_rp[s] = 0;
    slot_sum[s] = 0;
    slot_name[s][0] = '\0';
    slot_name_len[s] = 0;
}

/* ---- mini-shell helpers (0.05; core0 only, CPU stopped) ----
 * Name arguments arrive validated (1..16 chars) from
 * minishell.h's parser; helpers uppercase defensively like
 * slotdev_store_a does.  Duplicate policy lives in
 * minishell.h (ms_name_taken_a); these helpers only mutate. */

/* Is `name` registered on an A: slot other than `except`?
 * (except may be UINT32_MAX.)  FSP_DUP's rule. */
static bool slotdev_name_taken_a(const char *name, uint32_t except) {
    uint32_t n = 0;
    while (name[n] && n < SLOT_NAME_MAX) n++;
    for (uint32_t s = 0; s < SLOT_A_COUNT; s++) {
        if (s == except || slot_name_len[s] != n) continue;
        bool eq = true;
        for (uint32_t i = 0; i < n; i++) {
            char c = name[i];
            if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
            if (slot_name[s][i] != c) { eq = false; break; }
        }
        if (eq) return true;
    }
    return false;
}

/* First empty A: slot (unnamed, length 0), or -1. */
static int32_t slotdev_alloc_a(void) {
    for (uint32_t s = 0; s < SLOT_A_COUNT; s++) {
        if (slot_name_len[s] == 0 && slot_wp[s] == 0) return (int32_t)s;
    }
    return -1;
}

/* Rename A: slot `s` (also names an unnamed slot).  False
 * for a B: slot index or an empty name. */
static bool slotdev_rename_a(uint32_t s, const char *name) {
    if (s >= SLOT_A_COUNT || !name || !name[0]) return false;
    uint32_t n = 0;
    while (name[n] && n < SLOT_NAME_MAX) {
        char c = name[n];
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        slot_name[s][n] = c;
        n++;
    }
    slot_name[s][n] = '\0';
    slot_name_len[s] = n;
    return true;
}

/* Byte pointer + length for a slot's contents (TYPE):
 * catalog flash for B:, slot_data for A:.  RP is not touched.
 * Returns NULL for an invalid slot index. */
static const uint8_t *slotdev_data_ptr(uint32_t s, uint32_t *len_out) {
    if (s >= SLOT_VALID) return NULL;
    *len_out = slot_wp[s];
    return (s >= SLOT_A_COUNT)
        ? flash_catalog[s - SLOT_A_COUNT].data
        : slot_data[s];
}

/* Copy slot `src` (A: or B:) into A: slot `dst`, registering
 * `name` (NULL keeps the source name).  Slot-to-slot memcpy
 * plus slotdev_commit_a, so WP/RP/sum/name settle in one
 * place; the recomputed sum equals the source sum.  False
 * for a B: destination, self-copy, or an over-size source
 * (a catalog master larger than SLOT_SIZE). */
static bool slotdev_copy_to_a(uint32_t dst, uint32_t src, const char *name) {
    if (dst >= SLOT_A_COUNT || src >= SLOT_VALID || dst == src) return false;
    uint32_t len = 0;
    const uint8_t *p = slotdev_data_ptr(src, &len);
    if (!p || len > SLOT_SIZE) return false;
    memcpy(slot_data[dst], p, len);
    return slotdev_commit_a(dst, len, name ? name : slot_name[src]);
}

#endif /* SLOTDEV_H */
