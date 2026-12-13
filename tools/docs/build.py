"""Validate Doorstop sources and publish local HTML without approving items."""

from __future__ import annotations

import argparse
import importlib.metadata
from pathlib import Path
import subprocess
import sys


def add_toc_anchor(output: Path) -> int:
    """Repair Doorstop 3.2's generated TOC link target without changing sources."""
    changed = 0
    for path in (output / "documents").glob("*.html"):
        content = path.read_bytes()
        if b'href="#toc"' in content and b'id="toc"' not in content:
            if b"<main " not in content:
                raise RuntimeError(f"Cannot locate document main section: {path}")
            path.write_bytes(content.replace(b"<main ", b'<main id="toc" ', 1))
            changed += 1
    return changed


def main() -> int:
    """Run the pinned CLI with review and suspect-link checks enabled."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check-only", action="store_true")
    parser.add_argument("--output", type=Path, default=Path("docs/generated"))
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[2]
    if importlib.metadata.version("doorstop") != "3.2":
        parser.error("Doorstop 3.2 is required; install tools/docs/requirements-lock.txt")
    executable = [sys.executable, str(root / "tools/docs/doorstop_cli.py")]
    command = [*executable, "-j", str(root), "--no-reformat"]
    result = subprocess.run(command, cwd=root, check=False)
    if result.returncode != 0 or args.check_only:
        return result.returncode
    output = args.output if args.output.is_absolute() else root / args.output
    output = output.resolve()
    if not output.is_relative_to(root):
        parser.error("The generated output must stay inside the project")
    result = subprocess.run(
        [*executable, "publish", "all", str(output), "--html", "-j", str(root)],
        cwd=root,
        check=False,
    )
    if result.returncode == 0:
        count = add_toc_anchor(output)
        print(f"Added missing TOC anchors in {count} generated documents.")
    return result.returncode


if __name__ == "__main__":
    raise SystemExit(main())
