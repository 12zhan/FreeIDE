"""Check private CodeEditor staging, including a build below the FreeIDE Git root.

Run: python3 cmake/patches/check_modal_input.py /path/to/pinned/Lib-CodeEditor
The checkout can contain local first-party edits; staging must ignore and preserve them.
"""

import argparse
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile


BASE = "4e67fd0c33a927f49727f22b90b02862ddd7d3ab"
HELPER = Path(__file__).resolve().parents[1] / "CodeEditorModalInput.cmake"


def git(source, *args):
    return subprocess.check_output(["git", "-C", str(source), *args])


def check(source, temporary):
    temporary = Path(temporary)
    script = temporary / "check.cmake"
    output = temporary / "staged-path.txt"
    script.write_text(
        'cmake_minimum_required(VERSION 3.24)\n'
        f'set(freeide_codeeditor_source_dir [=[{source}]=])\n'
        f'set(CMAKE_BINARY_DIR [=[{temporary / "build"}]=])\n'
        f'include([=[{HELPER}]=])\n'
        f'file(WRITE [=[{output}]=] "${{freeide_codeeditor_source_dir}}")\n',
        encoding="utf-8",
    )
    subprocess.run(["cmake", "-P", str(script)], check=True)
    staged = Path(output.read_text(encoding="utf-8"))
    assert staged.name == "Lib-CodeEditor"
    model = staged / "include/huxerui/codeeditor/model.h"
    controller = staged / "include/huxerui/codeeditor/controller.h"
    assert "bool text_input_enabled = true;" in model.read_text(encoding="utf-8")
    assert "bool CancelComposition() const;" in controller.read_text(encoding="utf-8")
    assert "bool IsComposing() const;" in controller.read_text(encoding="utf-8")
    assert (staged / "HuxerUIProject.cmake").read_bytes() == git(source, "show", f"{BASE}:HuxerUIProject.cmake")
    profile = Path("3dparty/SweetLine/syntaxes/cpp.json")
    assert (staged / profile).read_bytes() == (source / profile).read_bytes()
    if os.name != "nt":
        assert (staged / "3dparty").is_symlink()
    before = (model.stat().st_mtime_ns, hashlib.sha256(model.read_bytes()).digest())
    subprocess.run(["cmake", "-P", str(script)], check=True)
    assert output.read_text(encoding="utf-8") == str(staged)
    assert before == (model.stat().st_mtime_ns, hashlib.sha256(model.read_bytes()).digest())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    source = parser.parse_args().source.resolve()
    assert git(source, "rev-parse", "HEAD").decode().strip() == BASE
    before = git(source, "status", "--porcelain=v1", "--untracked-files=all"), git(source, "diff", "HEAD", "--binary")
    # Cover both ordinary out-of-tree builds and SDK CLI build trees in the repo.
    with tempfile.TemporaryDirectory(prefix="freeide-modal-") as temporary:
        check(source, temporary)
    with tempfile.TemporaryDirectory(prefix="modal-check-", dir=HELPER.parent) as temporary:
        check(source, temporary)
    after = git(source, "status", "--porcelain=v1", "--untracked-files=all"), git(source, "diff", "HEAD", "--binary")
    assert before == after, "The upstream working tree changed"
    print("Modal-input staging passed: isolated, pinned, idempotent, vendor profiles unchanged.")


if __name__ == "__main__":
    main()
