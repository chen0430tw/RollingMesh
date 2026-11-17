"""Drive only windows belonging to the two test processes; no global input hooks."""
import ctypes as C,ctypes.wintypes as W,subprocess,time,os
from pathlib import Path
from PIL import Image
ROOT=Path(__file__).resolve().parents[1];OUT=ROOT/'out/profiling/ray_mme';OUT.mkdir(parents=True,exist_ok=True)
u=C.windll.user32;u.SetProcessDPIAware();u.PostMessageW.argtypes=[W.HWND,W.UINT,W.WPARAM,W.LPARAM];u.SetWindowPos.argtypes=[W.HWND,W.HWND,C.c_int,C.c_int,C.c_int,C.c_int,W.UINT]
callback=C.WINFUNCTYPE(W.BOOL,W.HWND,W.LPARAM)
for backend in ('vulkan','d3d12'):
 capture=OUT/('window_'+backend+'.ppm');logfile=OUT/('window_'+backend+'.log');env=os.environ.copy();env['VK_VALIDATION_VALIDATE_SYNC']='true'
 with logfile.open('w',encoding='utf-8') as log:
  p=subprocess.Popen([str(ROOT/'build_msvc/mmd_viewer.exe'),'--backend='+backend,'--hidden','--validation','--mme='+str(ROOT/'build_msvc/mme/offscreen_gbuffer/effect.rmefx'),'--controller='+str(ROOT/'vulkan/assets/MMD/Ray/ray_controller.pmx'),'--control=ray_controller.pmx:SunLight+:0.5','--control=ray_controller.pmx:Exposure+:0','--control=Gene_light.pmx:smile:0','--control=offscreen_gbuffer.x:Tint:0','--capture='+str(capture)],cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT,creationflags=0x08000000)
  hwnd=None
  @callback
  def enum(h,l):
   global hwnd
   pid=W.DWORD();u.GetWindowThreadProcessId(h,C.byref(pid));name=C.create_unicode_buffer(64);u.GetClassNameW(h,name,64)
   if pid.value==p.pid and name.value=='RME_MMD':hwnd=h;return False
   return True
  try:
   deadline=time.monotonic()+15
   while not hwnd and time.monotonic()<deadline:
    if p.poll() is not None:raise RuntimeError('viewer exited during startup')
    u.EnumWindows(enum,0);time.sleep(.1)
   if not hwnd:raise RuntimeError('test window not found')
   time.sleep(.8)
   for key in ('M','P','I','O',' '):
    u.PostMessageW(hwnd,0x0100,ord(key),0);u.PostMessageW(hwnd,0x0101,ord(key),0);time.sleep(.15)
   u.SetWindowPos(hwnd,None,40,40,820,640,0x14);time.sleep(.7)
   u.PostMessageW(hwnd,0x0010,0,0);p.wait(timeout=25)
  finally:
   if p.poll() is None:
    if hwnd:u.PostMessageW(hwnd,0x0010,0,0)
    try:p.wait(timeout=10)
    except subprocess.TimeoutExpired:p.terminate();p.wait(timeout=5)
 text=logfile.read_text(encoding='utf-8',errors='replace')
 if p.returncode or any(s not in text for s in ('physics=0','ik=0','outlines=0','validationErrors=0')):raise RuntimeError(backend+' interaction failed:\n'+text[-6000:])
 image=Image.open(capture)
 if image.size==(960,720):raise RuntimeError('resize did not change render dimensions')
 image.save(capture.with_suffix('.png'));print(backend,'offscreen MRT + Ray controller, M/P/I/O/pause, resize, capture, close: PASS',image.size,flush=True)
