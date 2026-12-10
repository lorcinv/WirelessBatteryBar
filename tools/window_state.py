"""Read-only Win32 inspection used alongside actual desktop interactions."""
import ctypes
from ctypes import wintypes as W
import json

u = ctypes.WinDLL('user32', use_last_error=True)
u.GetForegroundWindow.restype = W.HWND
u.GetWindowThreadProcessId.argtypes = [W.HWND, ctypes.POINTER(W.DWORD)]
u.GetClassNameW.argtypes = [W.HWND, W.LPWSTR, ctypes.c_int]
u.GetWindowTextW.argtypes = [W.HWND, W.LPWSTR, ctypes.c_int]
u.GetWindowRect.argtypes = [W.HWND, ctypes.POINTER(W.RECT)]
u.IsWindowVisible.argtypes = [W.HWND]
u.GetDpiForWindow.argtypes = [W.HWND]
rows = []
foreground = u.GetForegroundWindow()
callback = ctypes.WINFUNCTYPE(W.BOOL, W.HWND, W.LPARAM)
@callback
def inspect(h, _):
    cls, title = ctypes.create_unicode_buffer(256), ctypes.create_unicode_buffer(512)
    u.GetClassNameW(h, cls, len(cls)); u.GetWindowTextW(h, title, len(title))
    if cls.value.startswith('WirelessBatteryBar') or cls.value == 'Shell_TrayWnd':
        process = W.DWORD(); u.GetWindowThreadProcessId(h, ctypes.byref(process))
        box = W.RECT(); u.GetWindowRect(h, ctypes.byref(box))
        rows.append(dict(hwnd=h, pid=process.value, cls=cls.value, title=title.value,
            visible=bool(u.IsWindowVisible(h)), foreground=h == foreground,
            rect=[box.left,box.top,box.right,box.bottom], dpi=u.GetDpiForWindow(h)))
    return True
u.EnumWindows(inspect, 0)
print(json.dumps(dict(foreground=foreground, windows=rows), ensure_ascii=True, indent=2))
