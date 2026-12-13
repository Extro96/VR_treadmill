"""Check the installed Doorstop API and publisher in an isolated fixture."""

from __future__ import annotations

from pathlib import Path
import subprocess
import sys
import tempfile
import hashlib

import doorstop
from doorstop import settings

from build import add_toc_anchor


def main() -> int:
    """Create and check a temporary three-level traceability tree."""
    executable = [sys.executable, str(Path(__file__).with_name("doorstop_cli.py"))]
    settings.ADDREMOVE_FILES = False
    settings.REVIEW_NEW_ITEMS = False
    settings.STAMP_NEW_LINKS = False
    with tempfile.TemporaryDirectory(prefix="treadmill-doorstop-") as directory:
        root = Path(directory)
        tree = doorstop.build(root=str(root))
        req = tree.create_document(str(root / "requirements/req"), "REQ", digits=3)
        swr = tree.create_document(
            str(root / "requirements/swr"), "SWR", digits=3, parent="REQ"
        )
        tst = tree.create_document(
            str(root / "requirements/tst"), "TST", digits=3, parent="SWR"
        )
        parent = req.add_item()
        parent.text = "Fixture requirement."
        child = swr.add_item()
        child.text = "Fixture software specification."
        child.link(parent.uid)
        test = tst.add_item()
        test.text = "Fixture verification procedure; not an executed product test."
        test.link(child.uid)
        for item in (parent, child, test):
            item.set("source", "tooling smoke test")
            item.set("status", "draft")
            item.set("verification", "not_executed")
            item.save()
        assert child.get("source") == "tooling smoke test"
        before = {path: hashlib.sha256(path.read_bytes()).hexdigest() for path in (root / "requirements").rglob("*") if path.is_file()}
        result = subprocess.run(
            [*executable, "-j", str(root), "--no-reformat"], check=False
        )
        if result.returncode != 0:
            return result.returncode
        result = subprocess.run(
            [*executable, "publish", "all", str(root / "html"), "--html", "-j", str(root)],
            check=False,
        )
        if result.returncode != 0:
            return result.returncode
        assert add_toc_anchor(root / "html") == 3
        assert add_toc_anchor(root / "html") == 0, "Anchor repair must be idempotent"
        assert (root / "html/index.html").is_file()
        published_names = {path.name.casefold() for path in (root / "html").rglob("*.html")}
        assert all(f"{prefix}.html" in published_names for prefix in ("req", "swr", "tst")), published_names
        assert all(b'id="toc"' in path.read_bytes() for path in (root / "html/documents").glob("*.html"))
        after = {path: hashlib.sha256(path.read_bytes()).hexdigest() for path in (root / "requirements").rglob("*") if path.is_file()}
        assert before == after, "Validation/publication must not modify sources"
        print("PASS: Doorstop 3-level API, custom attributes, validation and HTML publication")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
