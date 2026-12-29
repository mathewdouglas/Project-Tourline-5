"""release_gate.py: a new 02.11 shader folder gets one race that is not counted. No game is started.

    .venv/Scripts/python scripts/test/release_gate_warm.py
"""
import subprocess
import tempfile
from pathlib import Path

import release_gate as g


def main():
    with tempfile.TemporaryDirectory() as d:
        tmp = Path(d)
        stage, old, out = tmp / 'stage', tmp / 'stage/v211/shadercache', tmp / 'out'
        old.mkdir(parents=True)
        (old / 'fplk1.bin').write_text('x')
        (stage / 'disc.env').write_text('GT5P_GAME_DIR=x')
        (stage / 'screens211.txt').write_text('x')
        ran = []
        g.DEFAULT_STAGE_211 = stage
        g.restore_seed_211 = lambda s: None
        g._run_tree = lambda cmd, env, t, exe: ran.append((cmd[cmd.index('-Tag') + 1], [a for a in cmd if a.startswith('RSX_FRAME_CSV=')][0])) \
            or subprocess.CompletedProcess(cmd, 0, '', '')
        real = g.shutil.copytree
        g.shutil.copytree = lambda a, b, **k: real(old, b, **k)     # never the private folder of this PC
        once = lambda tag: g.run_scene_once('monza_211', Path('gt5_211.exe'), tag, out / f'{tag}.csv', out, parse=False)
        out.mkdir()
        once('r1')
        once('r2')
        assert [t for t, _ in ran] == ['r1-warm', 'r1', 'r2'], ran
        assert ran[0][1].endswith('r1_warm.csv') and ran[1][1].endswith('r1.csv'), 'the first race writes its own file'
    print('PASS: a new folder gets one race that does not count, a used one none')


if __name__ == '__main__':
    main()
