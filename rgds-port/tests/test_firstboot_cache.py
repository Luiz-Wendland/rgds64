"""Cross-language format parity and rejection tests (synthetic bytes only)."""
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import source_firstboot_cache as cache


def run(binary):
    data = bytes([1, 2, 3, 4, 0, 255, 128])
    rules = hashlib.sha256(b"rules").digest()
    rom = hashlib.sha256(b"ROM").digest()
    args = ("fixture", "donor-v1", 7, rules, rom)
    with tempfile.TemporaryDirectory() as d:
        a, b = Path(d) / "c.cache", Path(d) / "py.cache"
        subprocess.run([str(binary), "write", str(a)], check=True)
        assert cache.load_cache(a, *args) == data
        cache.publish_cache(b, *args, data)
        subprocess.run([str(binary), "read", str(b)], check=True)
        assert a.read_bytes() == b.read_bytes()
        def reject(fn):
            try:
                fn()
            except (ValueError, OSError):
                return
            raise AssertionError("invalid cache accepted")
        reject(lambda: cache.load_cache(a, *args[:-1]))
        reject(lambda: cache.load_cache(a, *args[:-1], bytes(32)))
        reject(lambda: cache.load_cache(a, *args[:-1], hashlib.sha256(b"other").digest()))
        raw = bytearray(a.read_bytes()); raw[8] = 1
        raw[184:216] = hashlib.sha256(raw[:184]).digest(); a.write_bytes(raw)
        reject(lambda: cache.load_cache(a, *args))
        raw = bytearray(b.read_bytes()); raw[-1] ^= 1; a.write_bytes(raw)
        reject(lambda: cache.load_cache(a, *args))
        with a.open("wb") as f:
            f.truncate(cache.CACHE_MAX_BYTES + 217)
        reject(lambda: cache.load_cache(a, *args))
        a.unlink(); os.mkfifo(a)
        reject(lambda: cache.load_cache(a, *args))
        a.unlink(); a.symlink_to(b)
        reject(lambda: cache.load_cache(a, *args))
    print("PASS: C/Python identical cache bytes, cross-read, identity, stale version, malformed files")


if __name__ == "__main__":
    run(Path(sys.argv[1]).resolve())
