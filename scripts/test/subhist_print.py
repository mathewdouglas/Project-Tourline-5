"""Exercise the diagnostic's real formatter at and beyond its fixed-buffer boundary.

Extracts the formatter unchanged from src/gt5p_subhist.cpp into a standalone native
harness. Builds no game and launches no game; all artifacts stay in a temporary folder.
"""
import pathlib
import subprocess
import tempfile

from subhist import CLANG, ROOT, vcenv


def main():
    source = (pathlib.Path(ROOT) / 'src' / 'gt5p_subhist.cpp').read_text()
    formatter = source.split('namespace {\n', 1)[1].split('DWORD WINAPI dumper', 1)[0]
    harness = r'''
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
'''+formatter+r'''
int main() {
    int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); ++fails; } } while (0)
    CHECK(put(0, "%s %d", "foo", 7) == 5 && !s_dump_bad && !strcmp(s_buf, "foo 7"));
    CHECK(put(5, "%s", "") == 5 && !s_dump_bad);
    const int cap = (int)sizeof s_buf;
    CHECK(put(cap - 3, "X") == cap - 2 && !s_dump_bad);
    CHECK(put(cap - 2, "X") == cap - 2 && s_dump_bad);
    s_buf[0] = '!';
    CHECK(put(0, "must not write") == 0 && s_buf[0] == '!');
    s_dump_bad = false;
    CHECK(put(0, "%*s", cap, "") == 0 && s_dump_bad);
    s_dump_bad = false;
    s_buf[0] = '!';
    CHECK(put(-1, "bad offset") == 0 && s_dump_bad && s_buf[0] == '!');
    s_dump_bad = false;
    CHECK(put(cap - 1, "bad offset") == 0 && s_dump_bad);
    s_dump_bad = false;
    int o = 0;
    for (int i = 0; i < 70000; ++i)
        o = put(o, " h7.1.%04X 18446744073709551615 18446744073709551615", i);
    CHECK(s_dump_bad && o >= 0 && o < cap - 1);
    if (!fails) puts("subhist_print: all PASS");
    return fails ? 1 : 0;
}
'''
    with tempfile.TemporaryDirectory(prefix='subhist-print-', dir=pathlib.Path(ROOT) / 'scratch') as tmp:
        directory = pathlib.Path(tmp)
        cpp, exe = directory / 'print.cpp', directory / 'print.exe'
        cpp.write_text(harness)
        subprocess.run([CLANG, '/nologo', '/O2', '/MD', '/EHsc', '-std:c++20', str(cpp), '/Fe' + str(exe)],
                       cwd=directory, env=vcenv(), check=True)
        subprocess.run([str(exe)], cwd=directory, check=True)


if __name__ == '__main__':
    main()
