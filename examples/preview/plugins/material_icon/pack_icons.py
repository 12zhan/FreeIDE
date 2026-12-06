"""Pack the original PNGs in the asset order defined by the published map."""

import shlex
import struct
import sys
from pathlib import Path

source, destination = map(Path, sys.argv[1:])
destination.mkdir(parents=True, exist_ok=True)
for name in ('icon-theme.map', 'upstream.json', 'LICENSE', 'LICENSE-Lib-PluginKit.txt'):
    (destination / name).write_bytes((source / name).read_bytes())

mapping = (source / 'icon-theme.map').read_text(encoding='utf-8').splitlines()
assert mapping[0] == 'xide-icon-theme 1'
icons = []
for line in mapping[1:]:
    if line.startswith('asset '):
        _, _, path = shlex.split(line)
        icons.append((source / path).read_bytes())
with (destination / 'icon-images.bin').open('wb') as packed:
    packed.write(b'FIM1')
    packed.write(struct.pack('<I', len(icons)))
    for image in icons:
        packed.write(struct.pack('<I', len(image)))
        packed.write(image)
