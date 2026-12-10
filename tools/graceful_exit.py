"""Close only this project's running app through its hidden host window."""
import ctypes
from ctypes import wintypes
import time
import argparse
from pathlib import Path

args = argparse.ArgumentParser()
args.add_argument('--pid', type=int)
args.add_argument('--thread', type=int)
options = args.parse_args()

u = ctypes.WinDLL('user32', use_last_error=True)
u.FindWindowW.argtypes = [wintypes.LPCWSTR, wintypes.LPCWSTR]
u.FindWindowW.restype = wintypes.HWND
u.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
u.PostMessageW.restype = wintypes.BOOL
u.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
h = u.FindWindowW('WirelessBatteryBar.Host', None)
print('Existing host:', hex(h or 0))
if h:
    if options.pid:
        owner = wintypes.DWORD()
        u.GetWindowThreadProcessId(h, ctypes.byref(owner))
        if owner.value != options.pid:
            raise RuntimeError('Host belongs to another process; refusing shutdown')
    if not u.PostMessageW(h, 0x10, 0, 0):
        raise ctypes.WinError(ctypes.get_last_error())
    for _ in range(100):
        if not u.FindWindowW('WirelessBatteryBar.Host', None):
            break
        time.sleep(.1)
    else:
        raise RuntimeError('App did not close politely; no process was killed')
    print('WM_CLOSE completed; app host exited')
elif options.pid and options.thread:
    # The app's source-confirmed main thread owns its GetMessage loop. WM_QUIT
    # lets run() perform the same normal service/window cleanup as tray Exit.
    k = ctypes.WinDLL('kernel32', use_last_error=True)
    k.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    k.OpenProcess.restype = wintypes.HANDLE
    k.OpenThread.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    k.OpenThread.restype = wintypes.HANDLE
    k.GetProcessIdOfThread.argtypes = [wintypes.HANDLE]
    k.GetProcessIdOfThread.restype = wintypes.DWORD
    k.QueryFullProcessImageNameW.argtypes = [wintypes.HANDLE, wintypes.DWORD, wintypes.LPWSTR, ctypes.POINTER(wintypes.DWORD)]
    k.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    k.CloseHandle.argtypes = [wintypes.HANDLE]
    u.PostThreadMessageW.argtypes = [wintypes.DWORD, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
    process = k.OpenProcess(0x1000 | 0x100000, False, options.pid)
    thread = k.OpenThread(0x0800, False, options.thread)
    if not process or not thread:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        path, length = ctypes.create_unicode_buffer(32768), wintypes.DWORD(32768)
        if not k.QueryFullProcessImageNameW(process, 0, path, ctypes.byref(length)):
            raise ctypes.WinError(ctypes.get_last_error())
        expected = Path(__file__).resolve().parent.parent / 'dist' / 'WirelessBatteryBar' / 'WirelessBatteryBar.exe'
        if Path(path.value).resolve() != expected or k.GetProcessIdOfThread(thread) != options.pid:
            raise RuntimeError('Process path or thread owner differs; refusing shutdown')
        if not u.PostThreadMessageW(options.thread, 0x12, 0, 0):
            raise ctypes.WinError(ctypes.get_last_error())
        if k.WaitForSingleObject(process, 10000) != 0:
            raise RuntimeError('Main loop did not exit; no force-kill attempted')
        print(f'PID {options.pid} exited normally through its WM_QUIT message loop')
    finally:
        k.CloseHandle(thread)
        k.CloseHandle(process)
