"""Compress hub web assets reproducibly (gzip -9, mtime 0, no file name).

Usage: gzip_asset.py SRC [SRC...] DST  (several sources are concatenated)."""
import gzip
import sys


def main() -> int:
    *sources, dst = sys.argv[1:]
    parts = []
    for src in sources:
        with open(src, "rb") as f:
            parts.append(f.read())
    # Scripts are joined with ";" so that each one ends its last statement.
    data = parts[0] if len(parts) == 1 else b"\n;\n".join(p.rstrip(b"\n") for p in parts)
    with open(dst, "wb") as out:
        with gzip.GzipFile(filename="", mode="wb", fileobj=out, compresslevel=9, mtime=0) as gz:
            gz.write(data)
    return 0


if __name__ == "__main__":
    sys.exit(main())
