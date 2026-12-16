"""Pixel-shader variants of an offline library pass against a live run (0.6.3 variant study).

Usage: disc_shader_variants.py <library log> <live shader cache dir>

<library log> is RSX_SHADER_LIBRARY_LOG's output: one line per attempt,
"<program file> exp32 cube stencil unnorm samplers ghi shd unhi textures <shader hash>"
(hex, the fields of fp-profiles-v2). <live shader cache dir> is the compiler folder of a
live run's cache (for example <cache>/dxc-1.8.2502-sm60-v1); its <hash>.dxbc names are the
shaders that run compiled. Prints attempts, distinct shader texts, how many of the live
run's texts the pass reproduced, and how many live texts each program needed.
"""
import collections
import os
import sys


def main():
    log, cache = sys.argv[1], sys.argv[2]
    live = {f[:-5] for f in os.listdir(cache) if f.endswith('.dxbc')}
    by = collections.defaultdict(list)
    for line in open(log):
        p = line.split()
        if len(p) == 11:
            by[p[0]].append(p[10])
    attempts = sum(len(v) for v in by.values())
    texts = {h for v in by.values() for h in v}
    need = collections.Counter(len({h for h in v if h in live}) for v in by.values())
    print(f'programs {len(by)}  attempts {attempts} ({attempts / max(1, len(by)):.2f} per program)  distinct texts {len(texts)}')
    print(f'live texts reproduced {len(texts & live)}')
    print('live texts per program', sorted(need.items()))


if __name__ == '__main__':
    main()
