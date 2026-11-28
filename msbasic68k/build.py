#!/usr/bin/env python3
"""Unified build for the MS-BASIC 68K port (M6 factoring).

The source lives in parts/ as separate files joined at the
existing section boundaries:

  00-header.asm      file header (variant-neutral)
  10-config-sim.asm  layout comment + address EQUs, SIM variant
  10-config-hw.asm   layout comment + address EQUs, HW variant
  20-equates.asm     sizes / virtual-ZP slots / tokens
                     (ACIA addresses live in the config parts)
  30-entry-sim.asm   reset vectors at $0
  30-entry-hw.asm    HWENTRY stub at $30000 (EhBASIC CALL entry)
  40-core-a.asm      interpreter core A (tables, INIT, statements)
  50-machine.asm     machine layer (ACIA primitives, BRKCHK,
                     CRDO/STROUT, PRTDEC/DIV10)
  60-core-b.asm      interpreter core B (M3 FP core onward)

A variant is built by SELECTING its config + entry parts and
generating a top-level source (msbasic68k.asm /
msbasic68k-hw.asm) that INCLUDEs the parts in the order above;
asm68k-py expands the INCLUDEs, resolving the paths relative
to the top file.  The top-level sources are generated files --
edit the parts, not them.  (This replaces the M5f build_hw.py
string-rewrite of a single file; build_hw.py is now a thin
shim that runs this script's HW build for run_hw.py.  Until
2026-11-22 build.py concatenated the parts itself; the move
to INCLUDE top files is a pure build-structure change and the
images are byte-identical, as the pins below confirm.)

Flavours (M7): the core parts are cut at the EXT1 hook points
into small faithful/ext part PAIRS (41-reslst, 43-init,
45-crunch, 47-fetch, 48-excol, 49-if, 4B-print, 61-fevar,
63-feu3); a faithful
build takes the -f member of every pair, an EXT build the -x
member, and only an EXT build includes 70-ext1.asm (the EXT1
code layer) before 99-end.asm.  The faithful flavours are
pinned to a reference image -- that is the regression gate
below (expected size / BSD sum).  The pin was re-based on
2026-11-22 when the FCOMP signs-differ and PERFORM2/CPRTYP
fidelity fixes (found via the ASM.BAS port, golden-verified
in the redesign tree) were applied to the shared core; the
previous pin was 15492/32410 (sim) and 15500/17566 (hw).
The pin was re-based again on 2026-11-22 for the comma-NEXT
fix (NX_EXIT re-stacks NEXTRET on its comma branch -- the
backport of the redesign tree's R2-M4 Part 0 fix; see
next-comma-fix-results.md); the previous pin was 15496/23356
(sim) and 15504/58202 (hw).

Variants:
  sim      faithful $0 image, boots from its own reset vectors.
           -> msbasic68k.bin (15502 bytes, BSD sum 21454)
  hw       faithful $30000 landing-zone image for the
           EMUC68000-PGA2350B, entered with EhBASIC's
           CALL $30000 while EhBASIC runs.
           -> msbasic68k-hw.bin (15510 bytes, BSD sum 7283)
           -> msbasic68k-hw-loader.bas (DATA-embed loader)
  ext-sim  EXT1 $0 image -> msbasic68k-ext.bin
  ext-hw   EXT1 $30000 image -> msbasic68k-hw-ext.bin
           -> msbasic68k-hw-ext-loader.bas
  mez08    faithful $0 image for the MEZ68008/MEZ68030
           64 KB machines (EMUZ80_RP2040_PCB), ACIA $E000.
           -> msbasic68k-mez08.bin
  ext-mez08  EXT1 MEZ08 image (the shipped mez64K flavour)
           -> msbasic68k-mez08-ext.bin
  mez08p   faithful MEZ08 image with PHYSICAL BASIC-visible
           addressing (ADDRBASE 0; see 10-config-mez08p)
           -> msbasic68k-mez08p.bin
  ext-mez08p  EXT1 MEZ08P image
           -> msbasic68k-mez08p-ext.bin
  *-c      the M8 banner variants: the same four builds with
           the two-line banner (a "COPYRIGHT 1977 BY
           MICROSOFT CO." second line; parts/65-banner-c.asm)
           for screenshots.  The faithful banner stays the
           original one-liner (65-banner-o.asm).
           -> msbasic68k-c.bin / msbasic68k-hw-c.bin /
              msbasic68k-ext-c.bin / msbasic68k-hw-ext-c.bin
              (+ hw loaders)

(The faithful sums above are the post-M8 reference values:
M8's READY. fix -- no prompt after a stored line -- changed
the branch targets in MAIN, hence the sums, at unchanged
sizes.  Pre-M8: sim 32584, hw 5542.)

Usage: build.py [variant]  (no argument builds all)
Exit status 0 = built and every gate (size, BSD sum, layout
assertions) holds.
"""
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
PARTS = HERE / "parts"
ASM68K = Path.home() / "workspace/mc68000-selfhost/asm68k-py/asm68k.py"

# HW-variant layout (assertions ported from the M5f build_hw.py).
HW_ORG = 0x30000
HW_ZONE_END = 0x40000         # exclusive
HW_ZPBASE = 0x34000
HW_ZPSIZE = 0x332
HW_FNTABV = 0x34800
HW_FNTAB_SIZE = 0x300         # 64 records x 12 bytes (see GETFNM)
HW_TXTTABV = 0x35000
HW_MEMSIZV = 0x3F000
HW_STACKTOP = 0x40000

SIM_ZPBASE = 0x10000

# MEZ08-variant layout (64 KB machine, $0 image; see
# parts/10-config-mez08.asm).  STACKTOP is $10000 on purpose:
# only A0-A15 leave the CPU, so the stack descends from
# $FFFF on the bus while the interpreter's 32-bit sentinel
# comparisons stay exact.
MEZ_ZPBASE = 0x4200
MEZ_ZPSIZE = 0x332
MEZ_FNTABV = 0x4600
MEZ_FNTAB_SIZE = 0x300        # 64 records x 12 bytes (see GETFNM)
MEZ_TXTTABV = 0x4900
MEZ_MEMSIZV = 0xE000
MEZ_STACKTOP = 0x10000
MEZ_ZONE_END = 0x10000        # inclusive top (the wrap point)
MEZ_VARIANTS = ("mez08", "ext-mez08", "mez08p", "ext-mez08p")

BANNERS = {
    "sim": """\
;=====================================================================
; GENERATED by build.py from parts/ -- DO NOT EDIT.
; INCLUDE top source, SIM variant ($0 image, own reset vectors).
; Edit the part files in parts/ and rebuild with build.py.
;=====================================================================
""",
    "hw": """\
;=====================================================================
; GENERATED by build.py from parts/ -- DO NOT EDIT.
; INCLUDE top source, HW variant (Phase 1.5 Step 2) for the
; EMUC68000-PGA2350B landing zone $30000-$3FFFF, entered via
; EhBASIC CALL $30000.  Layout:
;   $30000  code (HWENTRY at the base; no reset vectors)
;   $34000  virtual zero page (ZP mirror)
;   $34800  FN definition table
;   $35000  TXTTAB (program text area)
;   $3F000  MEMSIZ (top of user RAM; string space grows down)
;   $40000  stack top (initial SSP)
; BYTES FREE = 40960.  ACIA $80E000/$80E001, as on the sim.
;=====================================================================
""",
    "ext-sim": """\
;=====================================================================
; GENERATED by build.py from parts/ -- DO NOT EDIT.
; INCLUDE top source, EXT1 SIM variant ($0 image, own reset
; vectors): the faithful core plus the EXT1 extension layer
; (&H literals, USR, DEEK/DOKE/LEEK/LOKE, INSTR, ELSE).
; Edit the part files in parts/ and rebuild with build.py.
;=====================================================================
""",
    "ext-hw": """\
;=====================================================================
; GENERATED by build.py from parts/ -- DO NOT EDIT.
; INCLUDE top source, EXT1 HW variant for the EMUC68000-PGA2350B
; landing zone $30000-$3FFFF, entered via EhBASIC CALL $30000:
; the faithful HW layout plus the EXT1 extension layer (&H
; literals, USR, DEEK/DOKE/LEEK/LOKE, INSTR, ELSE).  Layout:
;   $30000  code (HWENTRY at the base; no reset vectors)
;   $34400  virtual zero page (ZP mirror; +$400 vs the faithful
;           HW layout -- the EXT1 code outgrows its 16 KB budget)
;   $34800  FN definition table
;   $35000  TXTTAB (program text area)
;   $3F000  MEMSIZ (top of user RAM; string space grows down)
;   $40000  stack top (initial SSP)
; BYTES FREE = 40960.  ACIA $80E000/$80E001, as on the sim.
;=====================================================================
""",
    "mez08": """\
;=====================================================================
; GENERATED by build.py from parts/ -- DO NOT EDIT.
; INCLUDE top source, MEZ08 variant ($0 image, own reset
; vectors) for the MEZ68008/MEZ68030 64 KB machines:
;   $00000  code (reset vectors at $0/$4)
;   $04200  virtual zero page (ZP mirror)
;   $04600  FN definition table
;   $04900  TXTTAB (program text area)
;   $0E000  MEMSIZ (below the ACIA page $E000-$E0FF)
;   $10000  stack top (initial SSP; bus wraps to $FFFF down)
; BYTES FREE = 38656.  ACIA $E000/$E001.
;=====================================================================
""",
    "ext-mez08": """\
;=====================================================================
; GENERATED by build.py from parts/ -- DO NOT EDIT.
; INCLUDE top source, EXT1 MEZ08 variant ($0 image, own
; reset vectors) for the MEZ68008/MEZ68030 64 KB machines:
; the faithful MEZ08 layout plus the EXT1 extension layer
; (&H literals, USR, DEEK/DOKE/LEEK/LOKE, INSTR, ELSE).
; Layout and BYTES FREE (38656) as the faithful MEZ08 build.
; ACIA $E000/$E001.
;=====================================================================
""",
    "mez08p": """\
;=====================================================================
; GENERATED by build.py from parts/ -- DO NOT EDIT.
; INCLUDE top source, MEZ08P variant ($0 image, own reset
; vectors) for the MEZ68008/MEZ68030 64 KB machines: the
; MEZ08 layout with PHYSICAL BASIC-visible addressing
; (ADDRBASE 0) -- PEEK/POKE/USR take physical addresses
; 0-$FFFF as-is, the ACIA answers at its real $E000/$E001,
; the zero page at its real $4200.  Layout and BYTES FREE
; (38656) as the MEZ08 build.
;=====================================================================
""",
    "ext-mez08p": """\
;=====================================================================
; GENERATED by build.py from parts/ -- DO NOT EDIT.
; INCLUDE top source, EXT1 MEZ08P variant ($0 image, own
; reset vectors) for the MEZ68008/MEZ68030 64 KB machines:
; the faithful MEZ08P layout (physical BASIC-visible
; addressing, ADDRBASE 0) plus the EXT1 extension layer
; (&H literals, USR, DEEK/DOKE/LEEK/LOKE, INSTR, ELSE).
; Layout and BYTES FREE (38656) as the faithful MEZ08P
; build.  ACIA $E000/$E001.
;=====================================================================
""",
    "sim-c": """\
;=====================================================================
; GENERATED by build.py from parts/ -- DO NOT EDIT.
; INCLUDE top source, SIM variant ($0 image, own reset vectors)
; with the M8 COPYRIGHT banner variant (a second banner line,
; "COPYRIGHT 1977 BY MICROSOFT CO."), for screenshots.
; Edit the part files in parts/ and rebuild with build.py.
;=====================================================================
""",
    "hw-c": """\
;=====================================================================
; GENERATED by build.py from parts/ -- DO NOT EDIT.
; INCLUDE top source, HW variant ($30000 landing zone, EhBASIC
; CALL $30000) with the M8 COPYRIGHT banner variant (a second
; banner line, "COPYRIGHT 1977 BY MICROSOFT CO."), for
; screenshots.  Layout as the faithful HW variant.
;=====================================================================
""",
    "ext-sim-c": """\
;=====================================================================
; GENERATED by build.py from parts/ -- DO NOT EDIT.
; INCLUDE top source, EXT1 SIM variant ($0 image, own reset
; vectors) with the M8 COPYRIGHT banner variant (a second
; banner line, "COPYRIGHT 1977 BY MICROSOFT CO."), for
; screenshots.
;=====================================================================
""",
    "ext-hw-c": """\
;=====================================================================
; GENERATED by build.py from parts/ -- DO NOT EDIT.
; INCLUDE top source, EXT1 HW variant ($30000 landing zone,
; EhBASIC CALL $30000) with the M8 COPYRIGHT banner variant
; (a second banner line, "COPYRIGHT 1977 BY MICROSOFT CO."),
; for screenshots.  Layout as the EXT1 HW variant.
;=====================================================================
""",
}

# variant -> (combined src, bin, lst, c, expected size,
#             expected sum, loader name or None)
# A None expected size/sum (the EXT flavours and the -c banner
# variants) skips the byte-identity gate; the size/sum are
# reported instead.
TARGETS = {
    "sim": ("msbasic68k.asm", "msbasic68k.bin", "msbasic68k.lst",
            "msbasic68k.c", 15502, 21454, None),
    "hw": ("msbasic68k-hw.asm", "msbasic68k-hw.bin",
           "msbasic68k-hw.lst", "msbasic68k-hw.c", 15510, 7283,
           "msbasic68k-hw-loader.bas"),
    "ext-sim": ("msbasic68k-ext.asm", "msbasic68k-ext.bin",
                "msbasic68k-ext.lst", "msbasic68k-ext.c",
                None, None, None),
    "ext-hw": ("msbasic68k-hw-ext.asm", "msbasic68k-hw-ext.bin",
               "msbasic68k-hw-ext.lst", "msbasic68k-hw-ext.c",
               None, None, "msbasic68k-hw-ext-loader.bas"),
    "mez08": ("msbasic68k-mez08.asm", "msbasic68k-mez08.bin",
              "msbasic68k-mez08.lst", "msbasic68k-mez08.c",
              None, None, None),
    "ext-mez08": ("msbasic68k-mez08-ext.asm",
                  "msbasic68k-mez08-ext.bin",
                  "msbasic68k-mez08-ext.lst",
                  "msbasic68k-mez08-ext.c",
                  None, None, None),
    "mez08p": ("msbasic68k-mez08p.asm", "msbasic68k-mez08p.bin",
               "msbasic68k-mez08p.lst", "msbasic68k-mez08p.c",
               None, None, None),
    "ext-mez08p": ("msbasic68k-mez08p-ext.asm",
                   "msbasic68k-mez08p-ext.bin",
                   "msbasic68k-mez08p-ext.lst",
                   "msbasic68k-mez08p-ext.c",
                   None, None, None),
    "sim-c": ("msbasic68k-c.asm", "msbasic68k-c.bin",
              "msbasic68k-c.lst", "msbasic68k-c.c",
              None, None, None),
    "hw-c": ("msbasic68k-hw-c.asm", "msbasic68k-hw-c.bin",
             "msbasic68k-hw-c.lst", "msbasic68k-hw-c.c",
             None, None, "msbasic68k-hw-c-loader.bas"),
    "ext-sim-c": ("msbasic68k-ext-c.asm", "msbasic68k-ext-c.bin",
                  "msbasic68k-ext-c.lst", "msbasic68k-ext-c.c",
                  None, None, None),
    "ext-hw-c": ("msbasic68k-hw-ext-c.asm", "msbasic68k-hw-ext-c.bin",
                 "msbasic68k-hw-ext-c.lst", "msbasic68k-hw-ext-c.c",
                 None, None, "msbasic68k-hw-ext-c-loader.bas"),
}


def _order(config: str, entry: str, ext: bool,
           banner: str = "o") -> list:
    """The part sequence for one variant: the faithful/ext part
    pairs resolve by flavour, 70-ext1.asm is EXT-only, and the
    banner part (65-banner-o = the original one-line banner,
    65-banner-c = the M8 COPYRIGHT variant, 65-banner-m = the
    MS-BASIC 68K banner for the MEZ EXT build with its
    "MEZ08-EXT REV.1" identity line, 65-banner-n = the same
    banner for the faithful MEZ build with a "MEZ08 REV.1"
    identity line, 65-banner-p / 65-banner-q = the physical
    MEZ08P builds with "MEZ08-P REV.1" / "MEZ08-EXT-P REV.1"
    identity lines) resolves by the banner selector."""
    sfx = "x" if ext else "f"
    parts = ["00-header.asm", f"10-config-{config}.asm",
             "20-equates.asm", f"30-entry-{entry}.asm",
             "40-core-a.asm", f"41-reslst-{sfx}.asm",
             "42-core-a2.asm", f"43-init-{sfx}.asm",
             "44-core-a3.asm", f"45-crunch-{sfx}.asm",
             "46-core-a4.asm", f"47-fetch-{sfx}.asm",
             "48-core-a5.asm", f"48-excol-{sfx}.asm",
             "48-core-a5b.asm", f"49-if-{sfx}.asm",
             "4A-core-a6.asm", f"4B-print-{sfx}.asm",
             "4C-core-a7.asm", "50-machine.asm",
             "60-core-b.asm", f"61-fevar-{sfx}.asm",
             "62-core-b2.asm", f"63-feu3-{sfx}.asm",
             "64-core-b3.asm", f"65-banner-{banner}.asm",
             "66-core-b4.asm"]
    if ext:
        parts.append("70-ext1.asm")
    parts.append("99-end.asm")
    return parts


PART_ORDER = {
    "sim": _order("sim", "sim", False),
    "hw": _order("hw", "hw", False),
    "ext-sim": _order("sim", "sim", True),
    "ext-hw": _order("hw-x", "hw", True),
    "mez08": _order("mez08", "sim", False, "n"),
    "ext-mez08": _order("mez08", "sim", True, "m"),
    "mez08p": _order("mez08p", "sim", False, "p"),
    "ext-mez08p": _order("mez08p", "sim", True, "q"),
    "sim-c": _order("sim", "sim", False, "c"),
    "hw-c": _order("hw", "hw", False, "c"),
    "ext-sim-c": _order("sim", "sim", True, "c"),
    "ext-hw-c": _order("hw-x", "hw", True, "c"),
}

# ZPBASE per HW variant: the EXT1 image outgrows the faithful
# 16 KB code budget by 131 bytes, so the EXT HW layout moves
# its zero page up by $400 (see parts/10-config-hw-x.asm).
HW_ZPBASES = {"hw": 0x34000, "ext-hw": 0x34400,
              "hw-c": 0x34000, "ext-hw-c": 0x34400}


def bsd_sum(data: bytes) -> int:
    """The project's BSD sum: rotate the 16-bit sum right by 1
    per byte (LSB wraps to bit15), add the byte, mask to 16 bits.
    (Same definition as proto/tapedeck.py's bsd_sum.)"""
    s = 0
    for b in data:
        s = ((s >> 1) | ((s & 1) << 15)) & 0xFFFF
        s = (s + b) & 0xFFFF
    return s


def make_loader(data: bytes) -> str:
    """DATA-embed loader .bas in the build_puncher_v3.py pattern:
    POKE the binary to $30000, verify byte by byte against the
    DATA, fold the BSD sum over the loaded bytes, and stop --
    CALL $30000 is typed by hand afterwards.  (Ported verbatim
    from the M5f build_hw.py.)"""
    lines = []
    lines.append("10 REM ===== MS-BASIC 68K HW IMAGE LOADER =====")
    lines.append("20 REM POKE THE IMAGE TO $30000 AND VERIFY IT.")
    lines.append("30 REM BEFORE RUN (EVERY COLD START):")
    lines.append("40 REM   LOKE $844A,$30000")
    lines.append("50 REM   CLEAR")
    lines.append(f"60 REM IMAGE: {len(data)} BYTES, "
                 f"BSD SUM {bsd_sum(data)}")
    lines.append("70 REM AFTER 'LOAD OK':  CALL $30000")
    lines.append("80 REM MS-BASIC NEVER RETURNS. EXIT = RESET.")
    lines.append("100 READ NB")
    lines.append("110 FOR I=0 TO NB-1")
    lines.append("120 READ B")
    lines.append("130 POKE $30000+I,B")
    lines.append("140 NEXT")
    lines.append("150 REM --- VERIFY BYTES + BSD SUM ---")
    lines.append("160 RESTORE")
    lines.append("170 READ NB")
    lines.append("180 F=0: S=0")
    lines.append("190 FOR I=0 TO NB-1")
    lines.append("200 READ B")
    lines.append("210 V=PEEK($30000+I)")
    lines.append("220 S=INT(S/2)+32768*(S AND 1): S=S+V: "
                 "IF S>65535 THEN S=S-65536")
    lines.append('230 IF V<>B THEN F=F+1: '
                 'PRINT "MISMATCH AT +";I')
    lines.append("240 NEXT")
    lines.append(f'250 IF F=0 AND S={bsd_sum(data)} THEN '
                 f'PRINT "LOAD OK - {len(data)} BYTES AT $30000, '
                 f'SUM {bsd_sum(data)}": END')
    lines.append('260 PRINT "LOAD FAIL: ";F;" MISMATCHES, SUM=";S')
    lines.append(f"1000 DATA {len(data)}")
    ln = 1010
    for off in range(0, len(data), 16):
        chunk = ",".join(str(b) for b in data[off:off + 16])
        lines.append(f"{ln} DATA {chunk}")
        ln += 10
    return "\n".join(lines) + "\n"


def top_source(variant: str) -> str:
    """The per-flavour top-level source: the variant banner (a
    comment block) followed by one INCLUDE per part, in
    PART_ORDER.  asm68k-py resolves the paths relative to this
    file, i.e. parts/ below the tree root."""
    chunks = [BANNERS[variant]]
    for name in PART_ORDER[variant]:
        chunks.append(f' INCLUDE "parts/{name}"\n')
    return "".join(chunks)


def build(variant: str) -> bool:
    src_name, bin_name, lst_name, c_name, exp_len, exp_sum, \
        loader_name = TARGETS[variant]
    src = HERE / src_name
    src.write_text(top_source(variant))
    print(f"[{variant}] top source -> {src_name}")

    r = subprocess.run(
        [sys.executable, str(ASM68K), str(src), "--bin",
         str(HERE / bin_name), "--list", str(HERE / lst_name),
         "-o", str(HERE / c_name)],
        capture_output=True, text=True)
    print("asm68k:", (r.stdout + r.stderr).strip())
    if r.returncode != 0:
        print(f"[{variant}] FAIL: assembly error")
        return False

    data = (HERE / bin_name).read_bytes()
    got_sum = bsd_sum(data)
    print(f"[{variant}] image: {len(data)} bytes, BSD sum {got_sum}")
    ok = True

    def require(name, cond, detail):
        nonlocal ok
        print(("PASS" if cond else "FAIL"), "-", name, detail)
        ok = ok and cond

    if exp_len is not None:
        require("size matches the reference image",
                len(data) == exp_len, f"{len(data)} == {exp_len}")
        require("BSD sum matches the reference image",
                got_sum == exp_sum, f"{got_sum} == {exp_sum}")

    if variant in HW_ZPBASES:
        zpbase = HW_ZPBASES[variant]
        code_end = HW_ORG + len(data)
        print(f"[{variant}] image ${HW_ORG:05X}-${code_end - 1:05X}")
        require("code fits below ZPBASE",
                code_end <= zpbase,
                f"code end ${code_end:05X} <= ${zpbase:05X} "
                f"(headroom {zpbase - code_end} bytes)")
        require("ZP fits below FNTABV",
                zpbase + HW_ZPSIZE <= HW_FNTABV,
                f"${zpbase + HW_ZPSIZE:05X} <= ${HW_FNTABV:05X}")
        require("FN table fits below TXTTABV",
                HW_FNTABV + HW_FNTAB_SIZE <= HW_TXTTABV,
                f"${HW_FNTABV + HW_FNTAB_SIZE:05X} "
                f"<= ${HW_TXTTABV:05X}")
        require("everything inside the zone",
                HW_ORG >= 0x30000 and HW_MEMSIZV < HW_ZONE_END
                and HW_STACKTOP <= HW_ZONE_END,
                f"zone $30000-${HW_ZONE_END - 1:05X}")
        require("all bases even",
                all(v % 2 == 0 for v in
                    (HW_ORG, zpbase, HW_FNTABV, HW_TXTTABV,
                     HW_MEMSIZV, HW_STACKTOP)),
                "68K word/long alignment")
        print(f"BYTES FREE = {HW_MEMSIZV - HW_TXTTABV} "
              f"(MEMSIZ ${HW_MEMSIZV:05X} - TXTTAB ${HW_TXTTABV:05X})")
        loader = HERE / loader_name
        loader.write_text(make_loader(data))
        print(f"[{variant}] loader -> {loader.name} "
              f"({loader.stat().st_size} bytes of BASIC)")
    elif variant in MEZ_VARIANTS:
        code_end = len(data)
        print(f"[{variant}] image $00000-${code_end - 1:05X}")
        require("code fits below ZPBASE",
                code_end <= MEZ_ZPBASE,
                f"code end ${code_end:05X} <= ${MEZ_ZPBASE:05X} "
                f"(headroom {MEZ_ZPBASE - code_end} bytes)")
        require("ZP fits below FNTABV",
                MEZ_ZPBASE + MEZ_ZPSIZE <= MEZ_FNTABV,
                f"${MEZ_ZPBASE + MEZ_ZPSIZE:05X} <= "
                f"${MEZ_FNTABV:05X}")
        require("FN table fits below TXTTABV",
                MEZ_FNTABV + MEZ_FNTAB_SIZE <= MEZ_TXTTABV,
                f"${MEZ_FNTABV + MEZ_FNTAB_SIZE:05X} "
                f"<= ${MEZ_TXTTABV:05X}")
        require("everything inside the 64 KB machine",
                MEZ_MEMSIZV < MEZ_ZONE_END
                and MEZ_STACKTOP <= MEZ_ZONE_END,
                f"zone $00000-${MEZ_ZONE_END:05X}")
        require("all bases even",
                all(v % 2 == 0 for v in
                    (MEZ_ZPBASE, MEZ_FNTABV, MEZ_TXTTABV,
                     MEZ_MEMSIZV, MEZ_STACKTOP)),
                "68K word/long alignment")
        print(f"BYTES FREE = {MEZ_MEMSIZV - MEZ_TXTTABV} "
              f"(MEMSIZ ${MEZ_MEMSIZV:05X} - TXTTAB "
              f"${MEZ_TXTTABV:05X})")
    else:
        code_end = len(data)
        require("code fits below ZPBASE",
                code_end <= SIM_ZPBASE,
                f"code end ${code_end:05X} <= ${SIM_ZPBASE:05X} "
                f"(headroom {SIM_ZPBASE - code_end} bytes)")

    print(f"[{variant}] build:", "PASS" if ok else "FAIL")
    return ok


def main() -> int:
    args = sys.argv[1:]
    if not args:
        variants = ["sim", "hw", "ext-sim", "ext-hw",
                    "sim-c", "hw-c", "ext-sim-c", "ext-hw-c",
                    "mez08", "ext-mez08", "mez08p", "ext-mez08p"]
    elif len(args) == 1 and args[0] in TARGETS:
        variants = [args[0]]
    else:
        print("usage: build.py [sim|hw|ext-sim|ext-hw|"
              "sim-c|hw-c|ext-sim-c|ext-hw-c|"
              "mez08|ext-mez08|mez08p|ext-mez08p]")
        return 2
    ok = all([build(v) for v in variants])
    print("build:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
