#!/usr/bin/env python3
"""gen_catalog.py - generate flash_catalog.h for the MEZ68008
slot device B: band (Step 5, firmware 0.04).

Usage:
  python3 tools/gen_catalog.py [NAME=PATH ...]

With no arguments the standard set is used (ruling 5):
  ASCIIART.BAS  redesign/rvm/asciiart.bas      (314/D05D)
MIDSOAK.BAS and S7PROBE.BAS were retired from the catalog
2026-12-11 (Kyo): MIDSOAK is an EMUC-class soak (12.97G
cycles on the 64K sim, ~21 min at 10.286 MHz with no
output until the end, so it looks hung on the MEZ board).
Their masters stay in bench-r27/.
Paths are resolved relative to the msbasic-68k tree root
(three levels up from this script's folder) unless absolute.

Text masters (.BAS/.TXT/.DAT text) are canonicalized to CRLF
line endings (program-text canonical form; LOAD->SAVE round
trip is byte-identical).  A file containing non-text bytes is
stored as-is.  Two baked-image entries are always appended
after the text entries: EHBASIC.COM (the EhBASIC array in
ehbasic.c) and MSBASIC.COM (the MSBASIC68K array in
msbasic68k.c).  Their bytes are parsed from those C arrays
(not duplicated into flash_catalog.h); the header emits
extern declarations and points the catalog entries at the
existing arrays.  Each entry records name, data, length and
BSD sum (rotate right 1 per byte, add, mask 16).  The
generator re-extracts every emitted text array, re-parses
the image arrays, and verifies byte identity and sums
(including MSBASIC68K_BSD_SUM) before finishing; any
mismatch aborts.

Output: ../flash_catalog.h (next to the firmware main .c).
"""
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
FW = HERE.parent


def find_root() -> Path:
    for cand in (FW.parent, FW.parent.parent, FW.parent.parent.parent):
        if (cand / "redesign" / "rvm" / "asciiart.bas").exists():
            return cand
    return FW.parent.parent


ROOT = find_root()  # msbasic-68k/

DEFAULTS = [
    ("ASCIIART.BAS", "redesign/rvm/asciiart.bas"),
]

IMAGE_ENTRIES = [
    ("EHBASIC.COM", "ehbasic.c", "EhBASIC"),
    ("MSBASIC.COM", "msbasic68k.c", "MSBASIC68K"),
]

NAME_RE = re.compile(r"^[A-Za-z0-9._-]{1,16}$")


def bsd(data: bytes) -> int:
    s = 0
    for b in data:
        s = ((s >> 1) | ((s & 1) << 15)) + b
        s &= 0xFFFF
    return s


def is_text(data: bytes) -> bool:
    return all(b in (9, 10, 13) or 32 <= b < 127 for b in data)


def canonical_crlf(data: bytes) -> bytes:
    return data.replace(b"\r\n", b"\n").replace(b"\r", b"\n").replace(b"\n", b"\r\n")


def parse_c_array(path: Path, symbol: str) -> bytes:
    text = path.read_text()
    m = re.search(
        rf"const\s+uint8_t\s+{re.escape(symbol)}\s*"
        rf"(?:\[(\d*)\])?\s*=\s*\{{(.*?)\n\}};",
        text,
        re.S,
    )
    if not m:
        raise ValueError(f"array {symbol} not found in {path}")
    data = bytes(int(x, 16)
                 for x in re.findall(r"0x([0-9a-fA-F]{1,2})\b", m.group(2)))
    if m.group(1) and len(data) != int(m.group(1)):
        raise ValueError(
            f"{symbol}: parsed {len(data)} bytes, declared {m.group(1)}")
    return data


def parse_msbasic_sum(path: Path) -> int:
    m = re.search(r"#define\s+MSBASIC68K_BSD_SUM\s+(\d+)u", path.read_text())
    if not m:
        raise ValueError(f"MSBASIC68K_BSD_SUM not found in {path}")
    return int(m.group(1))


def c_array(name: str, data: bytes) -> str:
    lines = [f"static const uint8_t {name}[{len(data)}] = {{"]
    for i in range(0, len(data), 16):
        chunk = ",".join(f"0x{b:02x}" for b in data[i:i + 16])
        lines.append(f"    {chunk},")
    lines.append("};")
    return "\n".join(lines)


def main() -> int:
    specs = []
    if len(sys.argv) > 1:
        for arg in sys.argv[1:]:
            if "=" not in arg:
                print(f"ERROR: expected NAME=PATH, got {arg!r}", file=sys.stderr)
                return 1
            name, path = arg.split("=", 1)
            specs.append((name, path))
    else:
        specs = DEFAULTS

    entries = []
    for name, path in specs:
        name = name.upper()
        if not NAME_RE.match(name):
            print(f"ERROR: bad catalog name {name!r} (1-16 chars [A-Za-z0-9._-])",
                  file=sys.stderr)
            return 1
        p = Path(path)
        if not p.is_absolute():
            p = ROOT / path
        if not p.exists():
            print(f"ERROR: master not found: {p}", file=sys.stderr)
            return 1
        raw = p.read_bytes()
        data = canonical_crlf(raw) if is_text(raw) else raw
        entries.append({"name": name, "data": data, "sum": bsd(data),
                        "src": str(p.relative_to(ROOT)) if p.is_relative_to(ROOT) else str(p)})

    for name, filename, symbol in IMAGE_ENTRIES:
        p = FW / filename
        if not p.exists():
            print(f"ERROR: image source not found: {p}", file=sys.stderr)
            return 1
        try:
            data = parse_c_array(p, symbol)
        except ValueError as e:
            print(f"ERROR: {e}", file=sys.stderr)
            return 1
        entries.append({"name": name, "data": data, "sum": bsd(data),
                        "src": filename, "symbol": symbol})

    if len(entries) > 32:
        print("ERROR: catalog capacity is 32 entries", file=sys.stderr)
        return 1
    names = [e["name"] for e in entries]
    if len(set(names)) != len(names):
        print("ERROR: duplicate catalog names", file=sys.stderr)
        return 1

    out = []
    out.append("/* flash_catalog.h - GENERATED by tools/gen_catalog.py.")
    out.append(" * Do not edit by hand; regenerate from the masters.")
    out.append(" * B: band of the MEZ68008 slot device (slots 4..4+N-1),")
    out.append(" * read-only.  BSD sum: rotate right 1 per byte, add, mask 16. */")
    out.append("#ifndef FLASH_CATALOG_H")
    out.append("#define FLASH_CATALOG_H")
    out.append("")
    out.append("#include <stdint.h>")
    out.append("")
    out.append(f"#define FLASH_CATALOG_COUNT {len(entries)}u")
    out.append("")
    for i, e in enumerate(entries):
        out.append(f"/* {e['name']}: {len(e['data'])} bytes, sum {e['sum']:04X},"
                   f" master {e['src']} */")
        if "symbol" in e:
            out.append(f"extern const uint8_t {e['symbol']}[];")
        else:
            out.append(c_array(f"flash_catalog_data_{i}", e["data"]))
        out.append("")
    out.append("typedef struct {")
    out.append("    const char *name;")
    out.append("    const uint8_t *data;")
    out.append("    uint32_t len;")
    out.append("    uint16_t sum;")
    out.append("} flash_catalog_entry_t;")
    out.append("")
    out.append("static const flash_catalog_entry_t flash_catalog[FLASH_CATALOG_COUNT] = {")
    for i, e in enumerate(entries):
        data_sym = e.get("symbol", f"flash_catalog_data_{i}")
        out.append(f'    {{ "{e["name"]}", {data_sym},'
                   f' {len(e["data"])}u, 0x{e["sum"]:04X}u }},')
    out.append("};")
    out.append("")
    out.append("#endif /* FLASH_CATALOG_H */")
    text = "\n".join(out) + "\n"

    # Self-verify: re-extract emitted text arrays, re-parse
    # image arrays, and check bytes + sums.
    for i, e in enumerate(entries):
        if "symbol" in e:
            try:
                got = parse_c_array(FW / e["src"], e["symbol"])
            except ValueError as exc:
                print(f"ERROR: self-verify failed for {e['name']}: {exc}",
                      file=sys.stderr)
                return 1
            if f"extern const uint8_t {e['symbol']}[];" not in text:
                print(f"ERROR: self-verify failed for {e['name']}: "
                      "extern declaration missing", file=sys.stderr)
                return 1
        else:
            m = re.search(rf"flash_catalog_data_{i}\[\d+\] = \{{(.*?)\}};",
                          text, re.S)
            got = bytes(int(x, 16)
                        for x in re.findall(r"0x([0-9a-f]{2})", m.group(1)))
        if got != e["data"] or bsd(got) != e["sum"]:
            print(f"ERROR: self-verify failed for {e['name']}", file=sys.stderr)
            return 1
    try:
        ms_sum = parse_msbasic_sum(FW / "msbasic68k.h")
    except ValueError as exc:
        print(f"ERROR: self-verify failed for MSBASIC.COM: {exc}",
              file=sys.stderr)
        return 1
    ms_entry = next(e for e in entries if e["name"] == "MSBASIC.COM")
    if ms_entry["sum"] != ms_sum:
        print("ERROR: self-verify failed for MSBASIC.COM: "
              f"parsed sum {ms_entry['sum']} != MSBASIC68K_BSD_SUM {ms_sum}",
              file=sys.stderr)
        return 1

    dst = FW / "flash_catalog.h"
    dst.write_text(text)
    for e in entries:
        print(f"{e['name']}: {len(e['data'])} bytes sum {e['sum']:04X} ({e['src']})")
    print(f"wrote {dst} ({len(entries)} entries, self-verify OK)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
