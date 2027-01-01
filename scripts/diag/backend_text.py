"""The whole text of the D3D12 renderer: rsx_d3d12_backend.c with its parts (libs/video/d3d12/*.inc) in place, for tests
and tools that cut functions out of it.

    backend_text(runtime)           the text
    backend_text.py RUNTIME [OUT]   written to OUT, else to stdout
"""
import re
import sys
from pathlib import Path


def backend_text(runtime):
    video = Path(runtime) / "libs" / "video"

    def read(p):
        return p.read_text(encoding="utf-8").replace("\r\n", "\n")

    def part(m):                       # without its head, if it has one that a blank line ends
        text = read(video / m[1])
        return text.split("\n\n", 1)[-1]

    return re.sub(r'^#include "(d3d12/\w+\.inc)".*\n', part,
                  read(video / "rsx_d3d12_backend.c"), flags=re.M)


if __name__ == "__main__":
    text = backend_text(sys.argv[1]).encode("utf-8")
    if len(sys.argv) > 2:
        Path(sys.argv[2]).write_bytes(text)
    else:
        sys.stdout.buffer.write(text)
