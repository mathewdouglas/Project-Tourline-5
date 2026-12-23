"""Run a command on its own invisible Windows desktop, at idle priority.

Windows it opens cannot appear on, or take focus from, the desktop in use (a
game being measured there, for example). Usage: hidden_desktop.py <command...>
"""
import ctypes
from ctypes import wintypes as w
import os
import subprocess
import sys

IDLE_PRIORITY_CLASS = 0x40
GENERIC_ALL = 0x10000000


class STARTUPINFO(ctypes.Structure):
    _fields_ = [('cb', w.DWORD), ('r', w.LPWSTR), ('desktop', w.LPWSTR), ('title', w.LPWSTR)] + \
        [(n, w.DWORD) for n in ('x', 'y', 'xs', 'ys', 'xc', 'yc', 'fill', 'flags')] + \
        [('show', w.WORD), ('cb2', w.WORD), ('r2', ctypes.c_void_p), ('i', w.HANDLE), ('o', w.HANDLE), ('e', w.HANDLE)]


class PROCESS_INFORMATION(ctypes.Structure):
    _fields_ = [('process', w.HANDLE), ('thread', w.HANDLE), ('pid', w.DWORD), ('tid', w.DWORD)]


def run(command):
    import msvcrt
    user, kernel = ctypes.WinDLL('user32', use_last_error=True), ctypes.WinDLL('kernel32', use_last_error=True)
    user.CreateDesktopW.restype = w.HANDLE
    user.CreateDesktopW.argtypes = [w.LPCWSTR, w.LPCWSTR, ctypes.c_void_p, w.DWORD, w.DWORD, ctypes.c_void_p]
    kernel.WaitForSingleObject.argtypes = [w.HANDLE, w.DWORD]
    kernel.GetExitCodeProcess.argtypes = [w.HANDLE, ctypes.POINTER(w.DWORD)]
    name = f'pt5-test-{os.getpid()}'
    if not user.CreateDesktopW(name, None, None, 0, GENERIC_ALL, None):   # closed when this process ends
        raise ctypes.WinError(ctypes.get_last_error())
    sys.stdout.flush()
    handles = [msvcrt.get_osfhandle(f) for f in (0, 1, 2)]
    for h in handles:
        kernel.SetHandleInformation(w.HANDLE(h), 1, 1)
    si = STARTUPINFO(); si.cb = ctypes.sizeof(si); si.desktop = name; si.flags = 0x100
    si.i, si.o, si.e = handles
    pi = PROCESS_INFORMATION()
    line = ctypes.create_unicode_buffer(subprocess.list2cmdline(command))
    if not kernel.CreateProcessW(None, line, None, None, True, IDLE_PRIORITY_CLASS, None, None, ctypes.byref(si), ctypes.byref(pi)):
        raise ctypes.WinError(ctypes.get_last_error())
    kernel.WaitForSingleObject(pi.process, 0xFFFFFFFF)
    code = w.DWORD(); kernel.GetExitCodeProcess(pi.process, ctypes.byref(code))
    return code.value


if __name__ == '__main__':
    sys.exit(run(sys.argv[1:]))
