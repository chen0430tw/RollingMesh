"""Drive only the viewer started by this test using its own Win32 window.
Never sends global keyboard/mouse input. Audio is disabled. Outputs stay local.
"""
import argparse
import ctypes
from ctypes import wintypes as w
import os
from pathlib import Path
import subprocess
import time
args=argparse.ArgumentParser();args.add_argument('--exe');args=args.parse_args()
root=Path(__file__).resolve().parents[1];out=root/'out'/'profiling'/'session';out.mkdir(parents=True,exist_ok=True)
env=os.environ.copy()
for k in ['RME_SHOT','RME_FIXED_TIME','RME_RUN_SECONDS','RME_SCENE','RME_GPU_CSV','RME_AO_DEBUG']:env.pop(k,None)
env.update(RME_AUDIO='0',RME_VALIDATION='1',RME_RUN_SECONDS='20',RME_MENU='1',RME_SAVE_PATH=str(out/'player.rmesave'),RME_SCENE_SAVE=str(out/'saved.rmscene'))
user=ctypes.WinDLL('user32',use_last_error=True)
user.PostMessageW.argtypes=[w.HWND,w.UINT,w.WPARAM,w.LPARAM]
user.SetWindowPos.argtypes=[w.HWND,w.HWND,ctypes.c_int,ctypes.c_int,ctypes.c_int,ctypes.c_int,w.UINT]
user.GetClientRect.argtypes=[w.HWND,ctypes.POINTER(w.RECT)]
callback=ctypes.WINFUNCTYPE(w.BOOL,w.HWND,w.LPARAM)
user.EnumWindows.argtypes=[callback,w.LPARAM]
user.GetWindowThreadProcessId.argtypes=[w.HWND,ctypes.POINTER(w.DWORD)]
startup=subprocess.STARTUPINFO();startup.dwFlags|=subprocess.STARTF_USESHOWWINDOW;startup.wShowWindow=0
with (out/'session.log').open('w') as log,(out/'session.err').open('w') as err:
    process=subprocess.Popen([args.exe or str(root/'vulkan'/'vk_viewport.exe')],cwd=root/'vulkan',env=env,stdout=log,stderr=err,startupinfo=startup)
    hwnd=None
    def find_window(window,param):
        global hwnd
        pid=w.DWORD();user.GetWindowThreadProcessId(window,ctypes.byref(pid))
        if pid.value==process.pid:hwnd=window;return False
        return True
    deadline=time.monotonic()+60
    while time.monotonic()<deadline:
        user.EnumWindows(callback(find_window),0)
        if hwnd and 'mini playable:' in (out/'session.log').read_text(errors='replace'):break
        if process.poll() is not None:raise RuntimeError('viewer exited during startup')
        time.sleep(.1)
    if not hwnd:raise RuntimeError('viewer window missing')
    def key(code):user.PostMessageW(hwnd,0x100,code,0);user.PostMessageW(hwnd,0x101,code,0);time.sleep(.2)
    def wait_for(text):
        deadline=time.monotonic()+5
        while time.monotonic()<deadline:
            if text in (out/'session.log').read_text(errors='replace'):return
            time.sleep(.05)
        raise RuntimeError('missing action: '+text)
    key(0x78);wait_for('Game saved') # F9
    key(0x79);wait_for('Game loaded') # F10
    # Resize while paused; the menu's hit rectangles use the recreated swapchain.
    if not user.SetWindowPos(hwnd,None,0,0,1060,780,0x0002|0x0004|0x0010):raise ctypes.WinError(ctypes.get_last_error())
    time.sleep(.5)
    rect=w.RECT();user.GetClientRect(hwnd,ctypes.byref(rect));width=rect.right;height=rect.bottom
    def click(index):
        x=width//2;y=(height-320)//2+54+index*34+14
        user.PostMessageW(hwnd,0x202,0,(y<<16)|x);time.sleep(.3)
    click(3);wait_for('Scene exported')
    click(4);wait_for('Ambient occlusion disabled')
    click(4);wait_for('Ambient occlusion enabled')
    # Keyboard navigation remains functional after mouse selection.
    key(0x28);key(0x0D) # selected AO -> Quit
    code=process.wait(timeout=30)
if code:raise RuntimeError(f'viewer exit {code}')
errors=(out/'session.err').read_text(errors='replace')
if errors.strip():raise RuntimeError('validation stderr is not empty: '+errors[:1000])
assert (out/'player.rmesave').read_text().startswith('RME_SAVE 1')
assert 'prop ' in (out/'saved.rmscene').read_text() and 'gimi ' in (out/'saved.rmscene').read_text()
print('PASS: menu save/load/export/AO/mouse/keyboard/resize/quit; no validation errors')
print(out)
