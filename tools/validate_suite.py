"""Integrated window, mouse selection, placement and prefab round-trip on both RHIs."""
from pathlib import Path
import ctypes as C,ctypes.wintypes as W
import subprocess,tempfile,time,math,json,re
from PIL import ImageGrab,Image
ROOT=Path(__file__).resolve().parents[1];OUT=ROOT/'out/profiling/suite';OUT.mkdir(parents=True,exist_ok=True)
import os
# Studio keeps per-user engine settings (last project, layout, installed plugins); validators never touch the real ones.
def fresh_settings():
 os.environ['RME_SETTINGS_DIR']=tempfile.mkdtemp(prefix='rme_settings_');return Path(os.environ['RME_SETTINGS_DIR'])
fresh_settings()
u=C.windll.user32
u.SendMessageW.argtypes=[W.HWND,W.UINT,W.WPARAM,W.LPARAM];u.SendMessageW.restype=W.LPARAM
u.PostMessageW.argtypes=[W.HWND,W.UINT,W.WPARAM,W.LPARAM]
u.GetDlgItem.argtypes=[W.HWND,C.c_int];u.GetDlgItem.restype=W.HWND
u.GetParent.argtypes=[W.HWND];u.GetParent.restype=W.HWND
u.GetClientRect.argtypes=[W.HWND,C.POINTER(W.RECT)]
u.GetWindowRect.argtypes=[W.HWND,C.POINTER(W.RECT)]
u.SetThreadDpiAwarenessContext.argtypes=[C.c_void_p];u.SetThreadDpiAwarenessContext.restype=C.c_void_p
u.SetThreadDpiAwarenessContext(C.c_void_p(-4))
callback=C.WINFUNCTYPE(W.BOOL,W.HWND,W.LPARAM)
def text(h):
 n=u.SendMessageW(h,14,0,0)+1;b=C.create_unicode_buffer(n);u.SendMessageW(h,13,n,C.cast(b,C.c_void_p).value);return b.value
def item(h,i):
 v=u.GetDlgItem(h,i);assert v,f'missing {i}';return v
def write(h,i,s):
 b=C.create_unicode_buffer(str(s));assert u.SendMessageW(item(h,i),12,0,C.cast(b,C.c_void_p).value)
def click(h,i):u.SendMessageW(h,0x111,i,0)
def find(p,parent=None):
 out={}
 @callback
 def enum(h,_):
  pid=W.DWORD();u.GetWindowThreadProcessId(h,C.byref(pid));name=C.create_unicode_buffer(100);u.GetClassNameW(h,name,100)
  if pid.value==p.pid:out[name.value]=h
  return True
 if parent:u.EnumChildWindows(parent,enum,0)
 else:u.EnumWindows(enum,0)
 return out
def pages(root):
 out={}
 @callback
 def enum(h,_):
  name=C.create_unicode_buffer(100);u.GetClassNameW(h,name,100)
  if name.value=='RME_GuiFrame' and u.GetParent(h)==root:out[text(h)]=h
  return True
 u.EnumChildWindows(root,enum,0);return out
def wait(p,fn,label):
 end=time.monotonic()+35
 while time.monotonic()<end:
  v=fn()
  if v:return v
  if p.poll() is not None:raise RuntimeError(f'{label}: process exited {p.returncode}')
  time.sleep(.04)
 raise RuntimeError(label+': deadline')
def screenshot(h,path):
 old=u.SetThreadDpiAwarenessContext(C.c_void_p(-4));r=W.RECT();u.GetWindowRect(h,C.byref(r));ImageGrab.grab(bbox=(r.left,r.top,r.right,r.bottom)).save(path);u.SetThreadDpiAwarenessContext(old)
def message(h,m,x,y,flags=0):u.SendMessageW(h,m,flags,(int(y)<<16)|(int(x)&65535))
def extent(h):
 r=W.RECT();u.GetClientRect(h,C.byref(r));return r.right,r.bottom
def project(h,x,y,z):
 # Exact CLI camera below: yaw=0, pitch=30, target=(0,1,0), distance=15.
 w,height=extent(h);delta=(x,y-8.5,z-15*math.cos(math.pi/6));depth=-.5*delta[1]-math.cos(math.pi/6)*delta[2]
 up=math.cos(math.pi/6)*delta[1]-.5*delta[2];t=math.tan(math.pi/6)
 return round((.5+.5*delta[0]/(depth*t*w/height))*w),round((.5-.5*up/(depth*t))*height)
def place_fields(h,x,y,z,yaw=0,scale=1):
 for i,v in enumerate((x,y,z,yaw,scale)):write(h,1203+i,v)

def main():
 results={}
 for backend in ('vulkan','d3d12'):
  workspace=Path(tempfile.mkdtemp(prefix='rme_suite_'))
  scene=workspace/'scene.rmscene';scene.write_text('floor 0\nspawn 0 5\nbox 0 -0.1 0 12 0.1 12 0.15 0.19 0.24\n',encoding='utf-8')
  model=workspace/'方锥.obj';model.write_text('v -1 0 -1\nv 1 0 -1\nv 0 2 0\nv 0 0 1\nf 1 3 2\nf 1 4 3\nf 2 3 4\nf 1 2 4\n',encoding='utf-8')
  log=OUT/f'{backend}.log'
  with log.open('w',encoding='utf-8') as f:
   p=subprocess.Popen([str(ROOT/'build_msvc/rhi_viewer.exe'),f'--backend={backend}','--gui','--discard-on-close',f'--project={workspace}',f'--scene={scene}','--gui-report','--validation','--gamepad=0','--preview-yaw=0','--preview-pitch=30','--preview-distance=15','--preview-target=0,1,0',f'--capture={OUT/backend}.ppm'],cwd=ROOT,stdout=f,stderr=subprocess.STDOUT,creationflags=subprocess.CREATE_NO_WINDOW)
  read=lambda:log.read_text(encoding='utf-8',errors='replace')
  try:
   shell=wait(p,lambda:find(p).get('RME_EditorSuite'),'unified editor root')
   children=wait(p,lambda:find(p,shell) if {'RME_Gui','RME_Common_RHI'}<=find(p,shell).keys() else None,'both child viewport and editor')
   gui,view=children['RME_Gui'],children['RME_Common_RHI'];assert u.GetParent(gui)==shell and u.GetParent(view)==shell
   panels=wait(p,lambda:pages(gui) if len(pages(gui))==13 else None,'ten editor panels');a=panels['assets'];q=panels['placement']
   click(gui,104);write(a,601,model);click(a,603);wait(p,lambda:read().count('[editor-model] loaded=')>=1,'first model instance')
   click(gui,110);place_fields(q,2,0,0);click(q,1208);wait(p,lambda:'position=2,0,0' in read(),'specified position')
   click(gui,104);click(a,603);wait(p,lambda:read().count('[editor-model] loaded=')>=2,'same asset second independent instance')
   click(gui,110);place_fields(q,-2,0,0);click(q,1208);wait(p,lambda:'position=-2,0,0' in read(),'second instance transform')
   assert u.SendMessageW(item(q,1200),0x18B,0,0)==2
   # World volume selecting only the object at x=+2.
   for i,v in enumerate((1,-1,-1,3,3,1)):write(q,1212+i,v)
   click(q,1218);wait(p,lambda:'所选 1 /' in text(item(q,1224)),'world volume selection')
   click(q,1201);wait(p,lambda:'所选 2 /' in text(item(q,1224)),'select group')
   click(q,1222);prefab=workspace/'Prefabs/Selection.rmeprefab';wait(p,prefab.exists,'prefab saved')
   place_fields(q,0,0,-4);click(q,1223);wait(p,lambda:'[editor-prefab] instances=2 at=0,0,-4' in read(),'group instantiated at target')
   wait(p,lambda:u.SendMessageW(item(q,1200),0x18B,0,0)==4,'four independent placed objects')
   # Mouse point picking in the real embedded swapchain.
   x,y=project(view,2,1,0);message(view,0x201,x,y,1);message(view,0x202,x,y)
   wait(p,lambda:'[editor-selection] mouse selected=1' in read(),'mouse point pick')
   # Drag a large selection box; capture it before release to see the GPU marquee.
   w,h=extent(view);message(view,0x201,4,4,1);message(view,0x200,w-4,h-4,1);time.sleep(.2)
   screenshot(shell,OUT/f'{backend}_marquee.png');message(view,0x202,w-4,h-4)
   wait(p,lambda:'[editor-selection] mouse selected=4' in read(),'mouse rectangle selection')
   # Snap the group to a precisely projected ground point.
   write(q,1210,.5);write(q,1211,0);u.SendMessageW(item(q,1209),0xF1,1,0);click(q,1209);time.sleep(.25)
   x,y=project(view,1.5,0,2);message(view,0x201,x,y,1);message(view,0x202,x,y)
   wait(p,lambda:'[editor-placement] click=1.5,0,2' in read(),'mouse placement uses ray/plane target with snap')
   screenshot(shell,OUT/f'{backend}_suite.png')
   # A model + GPU emitter preset must really instantiate and move together.
   mixed=workspace/'Prefabs/WithSparks.rmeprefab'
   ref=json.dumps(str(model).replace('\\','/'),ensure_ascii=False)
   mixed.write_text('RME_PREFAB 1\n2\n"model" "Model" '+ref+' ""\n-1 0 0 0 1\n-1 0 -1 1 2 1\n0\n900 -9.81 .45 1\n"particles" "Sparks" "" ""\n1 .1 0 0 1\n-.2 0 -.2 .2 .5 .2\n0\n900 -9.81 .45 1\n',encoding='utf-8')
   write(q,1220,mixed);place_fields(q,0,0,0);click(q,1223)
   wait(p,lambda:'[editor-prefab] instances=2 at=0,0,0' in read(),'model and emitter prefab')
   wait(p,lambda:u.SendMessageW(item(q,1200),0x18B,0,0)==6,'mixed prefab objects')
   place_fields(q,0,0,3);click(q,1208);wait(p,lambda:'position=0,0,3 selected=2' in read(),'mixed prefab moves as group')
   wait(p,lambda:re.search(r'ticks [1-9]',text(item(panels['particles'],900))),'instantiated GPU emitter actually simulates')
   screenshot(shell,OUT/f'{backend}_effects.png')
   # F8 collapses the right-hand editor and returns its width to the viewport.
   original=extent(view)[0];u.PostMessageW(view,0x100,0x77,0);u.PostMessageW(view,0x101,0x77,0)
   wait(p,lambda:extent(view)[0]>original+100,'F8 full-width viewport')
   u.PostMessageW(view,0x100,0x77,0);u.PostMessageW(view,0x101,0x77,0);wait(p,lambda:extent(view)[0]==original,'F8 restores layout')
   u.PostMessageW(shell,0x10,0,0);assert p.wait(25)==0,read()[-5000:]
   data=read();assert 'validationErrors=0' in data and '[gui] frames=13' in data,data[-5000:]
   Image.open(OUT/f'{backend}.ppm').save(OUT/f'{backend}_scene.png')
   results[backend]=dict(workspace=str(workspace),integrated=True,instances=5,effect_prefab=True,world_range=True,mouse_pick=True,marquee=True,click_placement=True,snapping=True,prefab=True,layout_toggle=True,validation_errors=0)
  finally:
   if p.poll() is None:
    root=find(p).get('RME_EditorSuite')
    if root:u.PostMessageW(root,0x10,0,0)
    try:p.wait(8)
    except subprocess.TimeoutExpired:p.terminate();p.wait(5)
 (OUT/'report.json').write_text(json.dumps(results,indent=2)+'\n',encoding='utf-8');print(json.dumps(results,indent=2))

if __name__=="__main__":main()
