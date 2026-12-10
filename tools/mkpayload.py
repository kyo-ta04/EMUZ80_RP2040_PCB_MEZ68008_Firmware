#!/usr/bin/env python3
"""mkpayload.py - PC-side master -> transfer payload converter.

Usage:
  python3 tools/mkpayload.py <master-file> [NAME]
  python3 tools/mkpayload.py --check <payload-file>

Produces the EMUC PC transfer format consumed by the MEZ68008
boot-menu transfer mode (and by the EMUC shell LOAD verb):

  <byte count decimal> <BSD sum hex uppercase> <NAME>
  begin 644 <NAME>
  <uuencode lines, max 45 bytes each, 0 group as '`'>
  `
  end

Text masters are canonicalized to CRLF first (program-text
canonical form).  NAME defaults to the uppercased file name
(1-16 chars [A-Za-z0-9._-]).  --check verifies a payload's
byte count and BSD sum and prints the decoded name/length.
"""
import sys
from pathlib import Path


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


def uu_encode(data: bytes) -> list:
    def enc(v):
        return "`" if v == 0 else chr(v + 32)
    lines = []
    for i in range(0, len(data), 45):
        chunk = data[i:i + 45]
        out = [enc(len(chunk))]
        for j in range(0, len(chunk), 3):
            g = chunk[j:j + 3]
            g = g + b"\0" * (3 - len(g))
            out.append(enc(g[0] >> 2))
            out.append(enc(((g[0] & 3) << 4) | (g[1] >> 4)))
            out.append(enc(((g[1] & 15) << 2) | (g[2] >> 6)))
            out.append(enc(g[2] & 63))
        lines.append("".join(out))
    return lines


def uu_decode_line(line: str, want: int) -> bytes:
    def dec(c):
        return 0 if c == "`" else ord(c) - 32
    if not line:
        return b""
    n = dec(line[0])
    out = bytearray()
    body = line[1:]
    for j in range(0, len(body) - 3, 4):
        a, b, c, d = (dec(body[j]), dec(body[j + 1]),
                      dec(body[j + 2]), dec(body[j + 3]))
        out += bytes([(a << 2) | (b >> 4),
                      ((b & 15) << 4) | (c >> 2),
                      ((c & 3) << 6) | d])
    return bytes(out[:n])[:want]


def check(path: Path) -> int:
    lines = path.read_text().splitlines()
    lines = [ln.rstrip("\r") for ln in lines]
    idx = 0
    while idx < len(lines) and not lines[idx].strip():
        idx += 1
    hdr = lines[idx].split()
    count, ssum = int(hdr[0]), int(hdr[1], 16)
    name = hdr[2] if len(hdr) > 2 else "file"
    idx += 1
    if lines[idx].startswith("begin "):
        idx += 1
    data = bytearray()
    while idx < len(lines) and len(data) < count:
        ln = lines[idx]
        idx += 1
        if ln in ("`", "end", ""):
            continue
        data += uu_decode_line(ln, count - len(data))
    ok = len(data) == count and bsd(bytes(data)) == ssum
    print(f"{name}: {len(data)} bytes sum {bsd(bytes(data)):04X} "
          f"(header {count} {ssum:04X}) -> {'OK' if ok else 'NG'}")
    return 0 if ok else 1


def main() -> int:
    if len(sys.argv) >= 3 and sys.argv[1] == "--check":
        return check(Path(sys.argv[2]))
    if len(sys.argv) < 2:
        print(__doc__, file=sys.stderr)
        return 1
    src = Path(sys.argv[1])
    name = (sys.argv[2] if len(sys.argv) > 2 else src.name).upper()
    raw = src.read_bytes()
    data = canonical_crlf(raw) if is_text(raw) else raw
    out = [f"{len(data)} {bsd(data):04X} {name}", f"begin 644 {name}"]
    out += uu_encode(data)
    out += ["`", "end"]
    sys.stdout.write("\n".join(out) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
