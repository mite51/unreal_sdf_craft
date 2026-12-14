"""Verify the imported files against the recorded reference commit."""
from pathlib import Path
import subprocess

revision = "42e47c5e3f129c525bd6b1292bd790d416a7a8da"
root = Path(__file__).resolve().parents[1]
reference = root / "Native/Reference"
source = root.parent / "minecraft_sdf"
files = sorted(p for p in reference.rglob("*") if p.is_file() and p.name != "CMakeLists.txt")
for path in files:
    rel = path.relative_to(reference).as_posix()
    original = subprocess.check_output(["git", "-C", source, "show", f"{revision}:{rel}"])
    if original.replace(b"\r\n", b"\n") != path.read_bytes().replace(b"\r\n", b"\n"):
        raise SystemExit(f"Reference mismatch in {rel}")
print(f"Verified {len(files)} reference files at {revision}")
