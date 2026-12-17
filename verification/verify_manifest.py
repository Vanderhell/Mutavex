"""Verify or explicitly refresh the source-tree SHA-256 manifest."""

import hashlib
import json
import sys
from pathlib import Path

MANIFEST = Path("evidence/manifest.json")
EXCLUDED_DIRS = {".git", "build", "dist", "__pycache__"}


def inventory(root: Path) -> list[dict[str, object]]:
    paths = sorted(
        (
            path for path in root.rglob("*")
            if path.is_file()
            and path.relative_to(root).as_posix() != MANIFEST.as_posix()
            and not any(
                part in EXCLUDED_DIRS or part.startswith("build-")
                for part in path.relative_to(root).parts
            )
        ),
        key=lambda path: path.relative_to(root).as_posix(),
    )
    records: list[dict[str, object]] = []
    for path in paths:
        raw = path.read_bytes()
        records.append({
            "path": path.relative_to(root).as_posix(),
            "bytes": len(raw),
            "sha256": hashlib.sha256(raw).hexdigest(),
        })
    return records


def fingerprint(records: list[dict[str, object]]) -> str:
    digest = hashlib.sha256()
    for record in records:
        digest.update(str(record["path"]).encode("utf-8"))
        digest.update(b"\0")
        digest.update(str(record["sha256"]).encode("ascii"))
        digest.update(b"\n")
    return digest.hexdigest()


def main() -> int:
    if len(sys.argv) not in (2, 3) or (len(sys.argv) == 3 and sys.argv[2] != "--write"):
        print("usage: verify_manifest.py PROJECT_ROOT [--write]", file=sys.stderr)
        return 2
    root = Path(sys.argv[1]).resolve()
    path = root / MANIFEST
    records = inventory(root)
    tree_hash = fingerprint(records)
    if len(sys.argv) == 3:
        manifest = {
            "format": "Mutavex source manifest 1",
            "package_version": "0.1.0",
            "integrity_method": "SHA-256 over exact file bytes; source fingerprint hashes sorted UTF-8 POSIX paths, NUL, lowercase file SHA-256, and LF; manifest excluded",
            "file_count_excluding_manifest": len(records),
            "source_fingerprint_sha256": tree_hash,
            "files": records,
        }
        path.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8", newline="\n")
        print(f"manifest written: {len(records)} files, {tree_hash}")
        return 0
    try:
        manifest = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as error:
        print(f"manifest read failed: {error}", file=sys.stderr)
        return 1
    if manifest.get("files") != records:
        print("manifest file list, sizes, or hashes differ", file=sys.stderr)
        return 1
    if manifest.get("file_count_excluding_manifest") != len(records):
        print("manifest file count differs", file=sys.stderr)
        return 1
    if manifest.get("source_fingerprint_sha256") != tree_hash:
        print("manifest source fingerprint differs", file=sys.stderr)
        return 1
    print(f"manifest verified: {len(records)} files, {tree_hash}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
