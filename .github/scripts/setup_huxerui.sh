#!/usr/bin/env bash
set -euo pipefail

version=0.5.5
xlings install "xim:huxerui@$version" --yes --agent --use
actual=$(huxerui --version)
actual=${actual%$'\r'}
if [[ "$actual" != "huxerui $version" ]]; then
    printf 'Expected HuxerUI %s, found %s\n' "$version" "$actual" >&2
    exit 1
fi

# The installer cannot export variables to later GitHub Actions steps.
# Doctor may return nonzero for missing platform tools while still locating the SDK.
probe=$(huxerui doctor "$1" --operation build --json || true)
sdk=$(python3 -c '
import json
from pathlib import Path
import sys

for check in json.load(sys.stdin)["checks"]:
    if check["id"] == "huxerui_home" and check.get("detail"):
        path = Path(check["detail"])
        if (path / "include/huxerui/huxerui.h").is_file():
            print(path.as_posix())
            break
else:
    raise SystemExit("HuxerUI doctor did not report an installed SDK")
' <<< "$probe")
printf 'HUXERUI_HOME=%s\n' "$sdk" >> "$GITHUB_ENV"
printf '%s/bin\n' "$sdk" >> "$GITHUB_PATH"
printf 'HuxerUI %s SDK: %s\n' "$version" "$sdk"
