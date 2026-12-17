"""Expand a compressed verification fixture into the build directory."""

import gzip
import shutil
import sys
from pathlib import Path


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: prepare_evidence.py INPUT.csv.gz OUTPUT.csv", file=sys.stderr)
        return 2
    source, destination = map(Path, sys.argv[1:])
    try:
        with gzip.open(source, "rb") as compressed, destination.open("wb") as output:
            shutil.copyfileobj(compressed, output)
    except OSError as error:
        print(f"unable to expand verification fixture: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
