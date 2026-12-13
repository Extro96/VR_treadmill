"""Run Doorstop without automatic staging, review or link stamping."""

from doorstop import settings
from doorstop.cli.main import main


if __name__ == "__main__":
    settings.ADDREMOVE_FILES = False
    settings.REVIEW_NEW_ITEMS = False
    settings.STAMP_NEW_LINKS = False
    raise SystemExit(main())
