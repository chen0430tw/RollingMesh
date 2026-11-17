"""Exercise real preview windows, shared GPU output, mouse input and lifecycle; only test PIDs."""
from pathlib import Path
import ctypes as C,ctypes.wintypes as W,subprocess,time,json
from PIL import Image,ImageGrab,ImageChops,ImageStat
ROOT=Path(__file__).resolve().parents[1];OUT=ROOT/'out/profiling/preview';OUT.mkdir(parents=True,exist_ok=True)
u=C.windll.user32;u.SetProcessDPIAware()
u.SendMessageW.argtypes=[W.HWND,W.UINT,W.WPARAM,W.LPARAM];u.SendMessageW.restype=W.LPARAM
u.PostMessageW.argtypes=[W.HWND,W.UINT,W.WPARAM,W.LPARAM]
u.SetWindowPos.argtypes=[W.HWND,W.HWND,C.c_int,C.c_int,C.c_int,C.c_int,W.UINT]
u.GetClientRect.argtypes=[W.HWND,C.POINTER(W.RECT)];u.ClientToScreen.argtypes=[W.HWND,C.POINTER(W.POINT)]
u.ShowWindow.argtypes=[W.HWND,C.c_int];u.IsWindowVisible.argtypes=[W.HWND];u.SetForegroundWindow.argtypes=[W.HWND];u.GetDlgItem.argtypes=[W.HWND,C.c_int];u.GetDlgItem.restype=W.HWND
callback=C.WINFUNCTYPE(W.BOOL,W.HWND,W.LPARAM)
def wait(p,condition,label,timeout=30):
 end=time.monotonic()+timeout
 while time.monotonic()<end:
  if p.poll() is not None:raise RuntimeError(label+': exited '+str(p.returncode))
  if condition():return
  time.sleep(.05)
 raise RuntimeError(label+': timeout')
def key(h,k):u.SendMessageW(h,0x100,k,0);u.SendMessageW(h,0x101,k,0)
def xy(x,y):return (x&65535)|((y&65535)<<16)
def grab(h):
 rect=W.RECT();u.GetClientRect(h,C.byref(rect));point=W.POINT(0,0);u.ClientToScreen(h,C.byref(point))
 return ImageGrab.grab(bbox=(point.x,point.y,point.x+rect.right,point.y+rect.bottom)).convert('RGB')
def diff(a,b):return max(ImageStat.Stat(ImageChops.difference(a,b)).mean)
report=[]
for viewer in ('mmd_viewer','rhi_viewer'):
 for backend in ('vulkan','d3d12'):
  name=f'{viewer}_{backend}';logpath=OUT/f'{name}.log';found={}
  only=viewer=='mmd_viewer' and backend=='d3d12';disabled=viewer=='rhi_viewer' and backend=='vulkan'
  args=[str(ROOT/f'build_msvc/{viewer}.exe'),f'--backend={backend}','--preview-only' if only else '--preview=0' if disabled else '--preview','--gamepad=0','--preview-size=640x480','--preview-report','--preview-camera=front','--validation',f'--capture={OUT/name}.ppm']
  if viewer=='mmd_viewer':args+=['--physics=0','--vmd=none']
  else:args+=['--mmd='+str(ROOT/'vulkan/assets/MMD/Gene/Gene_light.pmx')]
  with logpath.open('w',encoding='utf-8') as log:
   p=subprocess.Popen(args,cwd=ROOT,stdout=log,stderr=subprocess.STDOUT,creationflags=0x08000000)
   @callback
   def enum(h,l):
    pid=W.DWORD();u.GetWindowThreadProcessId(h,C.byref(pid));cls=C.create_unicode_buffer(96);u.GetClassNameW(h,cls,96)
    if pid.value==p.pid:found[cls.value]=h
    return True
   main=None
   try:
    mainClass='RME_MMD' if viewer=='mmd_viewer' else 'RME_Common_RHI'
    wait(p,lambda:(u.EnumWindows(enum,0) or True) and mainClass in found,'main window startup');main=found[mainClass]
    if disabled:
     assert 'RME_Preview' not in found,'--preview=0 unexpectedly created preview'
     # F7 lazily creates GPU preview, no restart needed.
     key(main,0x76)
    wait(p,lambda:(u.EnumWindows(enum,0) or True) and 'RME_Preview' in found,'preview startup');preview=found['RME_Preview']
    if only:assert not u.IsWindowVisible(main),'preview-only should hide primary viewport'
    u.SetWindowPos(preview,W.HWND(-1),25,25,700,540,0x0040);u.SetForegroundWindow(preview);time.sleep(.7)
    baseline=grab(preview);baseline.save(OUT/f'{name}_initial.png')
    assert max(ImageStat.Stat(baseline).stddev)>10,'preview image is blank'
    # Right-drag orbit, including captured coordinates outside the original client bounds.
    u.SendMessageW(preview,0x204,2,xy(180,160));u.SendMessageW(preview,0x200,2,xy(300,205));u.SendMessageW(preview,0x205,0,xy(300,205));time.sleep(.3)
    orbited=grab(preview);assert diff(baseline,orbited)>2,'mouse orbit did not change preview'
    orbited.save(OUT/f'{name}_orbit.png')
    key(preview,ord('F'));time.sleep(.3);assert diff(baseline,grab(preview))<1,'F did not restore CLI camera'
    u.SendMessageW(preview,0x207,16,xy(180,160));u.SendMessageW(preview,0x200,16,xy(245,190));u.SendMessageW(preview,0x208,0,xy(245,190));time.sleep(.3)
    assert diff(baseline,grab(preview))>1,'middle-drag pan failed'
    key(preview,ord('F'));u.SendMessageW(preview,0x20A,120<<16,0);time.sleep(.3);assert diff(baseline,grab(preview))>1,'wheel zoom failed'
    key(preview,ord('F'));time.sleep(.2)
    # Losing capture must end a drag, even if no button-up arrives.
    u.SendMessageW(preview,0x204,2,xy(180,160));u.SendMessageW(preview,0x1F,0,0);u.SendMessageW(preview,0x200,2,xy(350,260));time.sleep(.2);assert diff(baseline,grab(preview))<1,'camera kept dragging after cancel'
    # Different preview aspect ratio gets letterboxing rather than a distorted camera.
    u.SetWindowPos(preview,W.HWND(-1),25,25,900,520,0x0040);time.sleep(.4);wide=grab(preview);wide.save(OUT/f'{name}_wide.png')
    assert max(wide.getpixel((2,wide.height//2)))<20,'missing aspect-preserving side bars'
    u.ShowWindow(preview,6);time.sleep(.25);u.ShowWindow(preview,9);time.sleep(.3)
    assert diff(wide,grab(preview))<1,'preview failed to recover from minimization'
    # Closing secondary surface hides it but must keep primary simulation alive.
    u.SendMessageW(preview,0x10,0,0);wait(p,lambda:not u.IsWindowVisible(preview),'close preview')
    if only:assert u.IsWindowVisible(main),'closing preview-only did not restore primary window'
    key(main,0x76);wait(p,lambda:u.IsWindowVisible(preview),'F7 reopen');time.sleep(.3)
    u.SetWindowPos(main,None,850,25,700,560,0x0014);time.sleep(.4)
    # Primary viewport uses the same input controller.
    key(main,ord('F'));u.SendMessageW(main,0x20A,120<<16,0);time.sleep(.2)
    # Editor child controls must not consume or forward preview hotkeys.
    key(main,0x75);wait(p,lambda:(u.EnumWindows(enum,0) or True) and 'RME_MonoEditor' in found,'script editor')
    editor=found['RME_MonoEditor'];code=u.GetDlgItem(editor,101);key(code,0x76);assert u.IsWindowVisible(preview),'editor F7 leaked into viewport'
    u.SendMessageW(editor,0x10,0,0)
    u.PostMessageW(main,0x10,0,0);p.wait(timeout=30)
   finally:
    if p.poll() is None:
     if main:u.PostMessageW(main,0x10,0,0)
     try:p.wait(timeout=10)
     except subprocess.TimeoutExpired:p.terminate();p.wait(timeout=5)
  text=logpath.read_text(encoding='utf-8',errors='replace')
  if p.returncode or 'validationErrors=0' not in text:raise RuntimeError(name+' failed\n'+text[-4000:])
  line=next(x for x in text.splitlines() if x.startswith('[preview]'))
  assert int(line.split('frames=')[1].split()[0])>10,line
  assert 'distance=2.7938' in line if viewer=='mmd_viewer' else 'distance=10.643' in line,line
  Image.open(OUT/f'{name}.ppm').save(OUT/f'{name}_source.png')
  report.append(dict(viewer=viewer,backend=backend,orbit=True,pan=True,zoom=True,reset=True,letterbox=True,focus_isolated=True,lifecycle=True,result=line,validationErrors=0))
  print(name,'preview GPU/orbit/pan/zoom/reset/resize/close/F7/focus: PASS',flush=True)
(OUT/'verification.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
