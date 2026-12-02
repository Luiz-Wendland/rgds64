#!/usr/bin/env python3
"""Run prepare/build/stage/verify with a synthetic title and the real BananaOS SDK."""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

TOOL = Path(__file__).resolve().parents[1] / "tools" / "miyoo64-port.py"


def run(*args, reject=None):
    result = subprocess.run(args, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if reject is not None:
        if result.returncode != 1 or reject not in result.stdout:
            raise AssertionError(f"expected rejection {reject!r}:\n{result.stdout}")
    elif result.returncode:
        raise AssertionError(result.stdout)
    return result.stdout


def main():
    if len(sys.argv) != 2:
        raise SystemExit(f"usage: {sys.argv[0]} BANANA_SDK")
    sdk = Path(sys.argv[1]).resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix="banana-package-") as tmp:
        root = Path(tmp)
        fixture = root / "fixture"
        tool = fixture / "tools" / TOOL.name
        tool.parent.mkdir(parents=True)
        shutil.copyfile(TOOL, tool)
        recipe = fixture / "ports/miyoo64/demo"
        recipe.mkdir(parents=True)
        common = recipe.parent.parent / "common"
        common.mkdir()
        (recipe / "Demo.sh").write_text(
            '#!/bin/sh\n'
            'entry="$(dirname "$0")/demo-game"\n'
            'mkdir -p "$entry/state"\n'
            'cd "$entry/state"\n'
            'exec ../demo\n')
        (common / "support.sh").write_text("#!/bin/sh\n# synthetic support\n")
        # Only a mock data marker used to exercise the private-input gate.
        synthetic_input = b"not a ROM: synthetic package fixture\n"
        donor = root / "donor"
        tree = donor / "fixture-port"
        tree.mkdir(parents=True)
        run("git", "-C", str(donor), "init", "-q")
        (tree / "assets.json").write_text("{}\n")
        (tree / "main.c").write_text(
            "#include <SDL2/SDL.h>\n"
            "int main(void) { SDL_Quit(); return 0; }\n")
        (tree / "Makefile").write_text(
            "demo: main.c\n"
            "\t$(BANANA_CC) -I$(BANANA_HEADERS) $< $(BANANA_SDL) $(BANANA_LINK_PATHS) -o $@\n")
        run("git", "-C", str(donor), "add", ".")
        run("git", "-C", str(donor), "-c", "user.name=fixture", "-c", "user.email=fixture@example.invalid",
            "commit", "-qm", "synthetic source")
        pin = run("git", "-C", str(donor), "rev-parse", "HEAD").strip()
        (recipe / "port.json").write_text(json.dumps({
            "schema": 1, "distribution": "source-and-patches-only", "game": "demo",
            "donor": {"commit": pin, "subdirectory": "fixture-port"},
            "patches": [],
            "private_input": {"path": "private.dat", "bytes": len(synthetic_input),
                              "sha1": hashlib.sha1(synthetic_input).hexdigest()},
            "build": {"kind": "make-bananaos", "directory": ".", "target": "demo",
                      "make_variables": {}, "audit_aarch64_runtime": True},
            "stage": {"launcher": "Demo.sh", "directory": "demo-game", "binary_name": "demo"},
            "stage_support": ["support.sh"],
        }))
        work, stage = root / "work", root / "package"

        def cli(cmd, *args, reject=None):
            return run(sys.executable, str(tool), cmd, "demo", *map(str, args), reject=reject)

        cli("prepare", donor, work)
        cli("build", work, sdk, reject="provide your own matching ROM")
        private_input = work / "fixture-port/private.dat"
        private_input.write_bytes(synthetic_input)
        cli("build", work, sdk)
        cli("stage", work, work / "nested", reject="outside RGDS64 and the worktree")
        cli("stage", work, stage)
        cli("stage", work, stage, reject="new directory")
        cli("verify", stage, "--sdk", sdk, "--work", work)

        entry = stage / "demo-game"
        receipt = json.loads((stage / ".rgds64-package.json").read_text())
        assert receipt["build"]["runtime"]["interpreter"] == "/lib/ld-linux-aarch64.so.1"
        assert set(receipt["files"]) == {"Demo.sh", "demo-game/demo", "demo-game/support.sh"}
        assert str(root) not in json.dumps(receipt) and str(sdk) not in json.dumps(receipt)
        assert not (entry / "state").exists()
        assert not (entry / "private.dat").exists()
        assert not (entry / "assets.json").exists()

        # Byte changes, private runtime output, unsafe types and bad modes are rejected.
        binary = entry / "demo"
        original = binary.read_bytes()
        binary.write_bytes(original + b"corruption")
        cli("verify", stage, reject="checksum mismatch")
        binary.write_bytes(original)
        binary.chmod(0o600)
        cli("verify", stage, reject="executable mode")
        binary.chmod(0o700)
        (entry / "state").mkdir()
        cli("verify", stage, reject="pristine package layout differs")
        (entry / "state").rmdir()
        alias = root / "alias"
        alias.symlink_to(stage, target_is_directory=True)
        cli("verify", alias, reject="ordinary directories")
        support = entry / "support.sh"
        support.unlink()
        support.symlink_to(common / "support.sh")
        cli("verify", stage, reject="file type")
        support.unlink()
        shutil.copyfile(common / "support.sh", support)
        cli("verify", stage, "--sdk", sdk, "--work", work)

        # Failed follow-up build invalidates earlier work receipt, not the package.
        private_input.unlink()
        cli("build", work, sdk, reject="provide your own matching ROM")
        assert not (work / ".rgds64-build.json").exists()
        cli("stage", work, root / "unbuilt", reject=".rgds64-build.json")
        assert not (root / "unbuilt").exists()
        cli("verify", stage)
        assert stat_owner_only(stage)
    print("Synthetic BananaOS prepare/build/stage/verify passed (no ROM or target execution).")


def stat_owner_only(path):
    return (path.stat().st_mode & 0o777) == 0o700


if __name__ == "__main__":
    main()
