"""Exercise the packaged Windows CLI with the public example plugin on a fresh CI runner."""

from pathlib import Path
import subprocess
import tempfile


EXAMPLE = "freeide.example.side-panel"


def command(executable, *args, expected_code=0, language="en"):
    run = subprocess.run(
        [str(executable), "--lang", language, *args], cwd=executable.parent,
        stdin=subprocess.DEVNULL, capture_output=True, encoding="utf-8", timeout=90,
    )
    if run.returncode != expected_code:
        raise RuntimeError(f"{args!r} exited {run.returncode}, expected {expected_code}: {run.stderr.strip()}")
    return run.stdout


def main():
    root = Path(__file__).resolve().parents[2]
    staging = root / "examples/preview/.huxerui/package/windows/release/staging"
    executable = staging / "FreeIDE.exe"
    assert executable.is_file(), f"Missing staged executable: {executable}"
    assert "用法" in command(executable, "help", language="zh")
    with tempfile.TemporaryDirectory() as directory:
        source = Path(directory) / "示例.md"
        source.write_text("# 插件测试\n", encoding="utf-8")
        assert "插件测试" in command(executable, "convert", str(source), "-")
    assert EXAMPLE not in command(executable, "plugin", "list")
    assert EXAMPLE in command(executable, "plugin", "search", EXAMPLE)
    command(executable, "plugin", "install", EXAMPLE, expected_code=2)
    assert EXAMPLE not in command(executable, "plugin", "list")
    assert EXAMPLE in command(executable, "plugin", "install", EXAMPLE, "--yes")
    listing = command(executable, "plugin", "list")
    assert any(line.startswith(f"{EXAMPLE}\t") and line.endswith("\tenabled") for line in listing.splitlines())
    assert "No newer compatible release." in command(executable, "plugin", "update", EXAMPLE, "--yes")
    print("Plugin search, explicit approval, installation, catalog persistence, and update check passed")


if __name__ == "__main__":
    main()
