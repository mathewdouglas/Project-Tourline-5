"""Windows' own records in problem reports (launcher/crash_report.h attach_windows_events).

1. Parser: an Application Error 1000 record in the current named-field form and
   the older unnamed form, and XML entities.
2. Live: a tiny program named gt5.exe faults inside the C runtime
   (a null pointer into ucrtbase.dll's strlen, so the fault is in a DLL). Windows writes Application Error 1000
   for it; attach_windows_events must find it by process id, turn an exit-code
   'error' into a crash, and name the faulting module in the title.
   Needs Windows Error Reporting enabled (the default); skipped with a note if
   no record appears.
3. PT5_REPORT_WINDOWS_EVENTS=0 attaches nothing.
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
CLANG = r"C:\Program Files\LLVM\bin\clang-cl.exe"

HARNESS = r'''
#define NOMINMAX
#define PT5_VERSION "test"
#define PT5_REVISION "test"
#include "launcher/crash_report.h"
#include <cstdio>
using namespace crash_report;
int main(int argc, char** argv) {
    if (argc > 1 && !strcmp(argv[1], "parse")) {
        auto e = parse_event("<Event><System><EventID>1000</EventID><TimeCreated SystemTime='2026-12-09T05:27:01.8985338Z'/></System>"
            "<EventData><Data Name='AppName'>gt5.exe</Data><Data Name='ModuleName'>nvwgf2umx.dll</Data>"
            "<Data Name='PackageFullName'></Data><Data Name='Empty'/><Data Name='Path'>C:\\a &amp; b\\&lt;x&gt;</Data></EventData></Event>");
        if (e.id != 1000 || e.time != "2026-12-09T05:27:01" || event_field(e, "AppName") != "gt5.exe" ||
            event_field(e, "ModuleName") != "nvwgf2umx.dll" || event_field(e, "Path") != "C:\\a & b\\<x>" || e.data.size() != 5) {
            printf("FAIL named\n"); return 1; }
        auto o = parse_event("<Event><System><EventID Qualifiers='0'>1000</EventID></System><EventData><Data>gt5.exe</Data><Data>1.0</Data></EventData></Event>");
        if (o.id != 1000 || o.data.size() != 2 || o.data[0].first != "Data0" || o.data[0].second != "gt5.exe") { printf("FAIL unnamed\n"); return 1; }
        printf("parse ok\n"); return 0;
    }
    // attach <pid> <code hex>
    Analysis a; a.kind = Kind::error; a.code = strtoul(argv[3], nullptr, 16); a.what = "exited with code";
    attach_windows_events(a, 300000, strtoul(argv[2], nullptr, 10), "C:\\nowhere-pt5-test", 8000);
    printf("what=%s\nkind=%d\nevents=%zu\n", a.what.c_str(), (int)a.kind, a.windows_events.size());
    for (auto& d : a.detail) printf("detail=%s\n", d.c_str());
    return 0;
}
'''

# Faults inside a DLL: ucrtbase.dll's strlen called through GetProcAddress with
# a null pointer, so no compiler can inline it into the exe.
CRASHER = r'''
#include <windows.h>
int main() {
    auto f = (size_t (*)(const char*))GetProcAddress(LoadLibraryA("ucrtbase.dll"), "strlen");
    volatile const char* p = nullptr;
    return f ? (int)f((const char*)p) : 2;
}
'''


def build(src, out, work, extra=()):
    c = work / (out.stem + '.cpp')
    c.write_text(src)
    r = subprocess.run([CLANG, '/nologo', '/std:c++20', '/EHsc', '/O1', '/MD', '/utf-8', '/DUNICODE', '/D_UNICODE',
                        '/D_CRT_SECURE_NO_WARNINGS', '/I', str(ROOT), '/Fo' + str(work / (out.stem + '.obj')),
                        '/Fe' + str(out), str(c), *extra], capture_output=True, text=True, cwd=work)
    assert r.returncode == 0, r.stdout + r.stderr


def main():
    work = Path(tempfile.mkdtemp(prefix='pt5-events-', dir=ROOT / 'scratch'))
    try:
        harness = work / 'harness.exe'
        build(HARNESS, harness, work, ('/link', 'user32.lib', 'shell32.lib', 'ole32.lib', 'dxgi.lib', 'advapi32.lib'))
        r = subprocess.run([str(harness), 'parse'], capture_output=True, text=True)
        assert r.returncode == 0 and 'parse ok' in r.stdout, r.stdout + r.stderr
        print('PASS: event XML parsed (named, unnamed, entities, empty fields)')

        crasher = work / 'gt5.exe'
        build(CRASHER, crasher, work)
        # The launcher starts the game with CREATE_DEFAULT_ERROR_MODE; so does this.
        p = subprocess.Popen([str(crasher)], creationflags=0x04000000)
        code = p.wait(timeout=60) & 0xFFFFFFFF
        assert (code & 0xF0000000) == 0xC0000000, hex(code)
        r = subprocess.run([str(harness), 'attach', str(p.pid), '%X' % code], capture_output=True, text=True, timeout=60)
        out = r.stdout
        if 'events=0' in out:
            print('SKIP: no Application Error record appeared for the test crash (Windows Error Reporting off?)')
        else:
            assert 'kind=1' in out, out                          # error -> crash
            assert 'what=crashed (' in out and ') in ' in out, out
            assert 'gt5.exe' not in out.split('what=')[1].split('\n')[0], out
            assert 'detail=[windows] Application Error: ' in out, out
            print('PASS: real crash record found by process id; title ' + out.split('what=')[1].split('\n')[0])
        env = {**os.environ, 'PT5_REPORT_WINDOWS_EVENTS': '0'}
        r = subprocess.run([str(harness), 'attach', str(p.pid), '%X' % code], capture_output=True, text=True, env=env, timeout=60)
        assert 'events=0' in r.stdout and 'kind=4' in r.stdout, r.stdout
        print('PASS: PT5_REPORT_WINDOWS_EVENTS=0 attaches nothing')
    finally:
        shutil.rmtree(work, ignore_errors=True)


if __name__ == '__main__':
    main()
