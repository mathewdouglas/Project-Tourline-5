"""Which of GT5's pixel programs hold the track's painted light, and in what form (rsx_rt_split.h, rt_sp_track).

    .venv/Scripts/python scripts/diag/rt_track_light.py <FP_HLSL_DUMP folder>...

One input of these programs (tc1 to tc3) has the sun's light with its painted shadows in rgb and how much of the sky's
light there is in w. Lists the forms: the input, what rgb is multiplied by on the way (K a constant, tex a texture with
finer shadows, angle the sun's angle), whether the program knows its place in the world, whether it reads GT5's shadow map.
The dumps come from the game: keep them out of git.
"""
import collections
import re
import sys
from pathlib import Path

REG = r'[rh]\[\d+\]'


def writes(line, reg):
    m = re.search(re.escape(reg) + r'\.([xyzw]+) = ', line)
    return m and 'x' in m[1]


def kind(lines, upto, reg, deep=True):
    for t in range(upto - 1, -1, -1):
        if not writes(lines[t], reg):
            continue
        d = lines[t]
        if '.Sample' in d:
            return 'tex'
        if 'dot(' in d:
            return 'angle'
        z = re.search(r'\(\((%s)\)\.\w+\) \* \(\(fp_constants' % REG, d)
        if z and deep:
            return kind(lines, t, z[1], False) + '*K'
        return '?'
    return '?'


def form(text):
    i = text.find(' rsx_mv_inner(PSInput input)')
    i = i if i >= 0 else text.find('main(PSInput')
    body = text[i:]
    lines = body[:body.find('\n}')].split('\n')
    for k, l in enumerate(lines):
        m = re.search(r'\(\(input\.(tc[1-8])\)\.xyzw\); (%s)\.xyzw = ' % REG, l)
        if not m:
            continue
        r = re.escape(m[2])
        sky = next((j for j in range(k + 1, len(lines))
                    if re.search(r'\(\(\(%s\)\.wwww\) \* \(\(fp_constants\[\d+\]\)\.\w+\) \+ \(\(' % r, lines[j])), None)
        if sky is None:
            continue
        by = []
        for j in range(k + 1, sky + 1):
            q = (re.search(r'\(\(%s\)\.xyzw\) \* \(\((%s|fp_constants)' % (r, REG), lines[j])
                 or re.search(r'\(\((%s)\)\.\w+\) \* \(\(%s\)\.xyzw\)' % (REG, r), lines[j]))
            if q:
                by.append('K' if q[1] == 'fp_constants' else kind(lines, j, q[1]))
        if by:
            place = bool(re.search(r'\(-\(\(input\.tc\d\)\.xyzw\)\) \+ \(\(fp_constants', body))
            return m[1], ' '.join(by), 'place' if place else '-', 'shadow map' if re.search(r'tex\[?13\]?\.S', body) else '-'
    return None


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    forms, example, n = collections.Counter(), {}, 0
    for folder in sys.argv[1:]:
        for f in sorted(Path(folder).iterdir()):
            s = f.read_text(encoding='latin-1')
            if 'PSInput' not in s:
                continue
            n += 1
            k = form(s)
            if k:
                forms[k] += 1
                example.setdefault(k, f.stem)
    print(f'{n} programs, {sum(forms.values())} with painted light')
    for k, c in forms.most_common():
        print(f'{c:5} ', *(f'{x:12}' for x in k), example[k])


if __name__ == '__main__':
    main()
