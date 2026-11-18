"""Real desktop input, source-scene selection, project save/open and CLI reopen."""
from pathlib import Path
import ctypes as C,ctypes.wintypes as W
import subprocess,tempfile,time,json,math,re
from PIL import Image
from validate_suite import u,item,text,write,click,find,pages,wait,extent,screenshot,ROOT
OUT=ROOT/'out/profiling/project';OUT.mkdir(parents=True,exist_ok=True)
u.SetWindowPos.argtypes=[W.HWND,W.HWND,C.c_int,C.c_int,C.c_int,C.c_int,W.UINT]
u.SetForegroundWindow.argtypes=[W.HWND]
u.WindowFromPoint.argtypes=[W.POINT];u.WindowFromPoint.restype=W.HWND
u.SetCursorPos.argtypes=[C.c_int,C.c_int]
class Mouse(C.Structure):_fields_=[('dx',W.LONG),('dy',W.LONG),('data',W.DWORD),('flags',W.DWORD),('time',W.DWORD),('extra',C.c_size_t)]
class Keyboard(C.Structure):_fields_=[('key',W.WORD),('scan',W.WORD),('flags',W.DWORD),('time',W.DWORD),('extra',C.c_size_t)]
class Payload(C.Union):_fields_=[('mouse',Mouse),('key',Keyboard)]
class Input(C.Structure):_fields_=[('kind',W.DWORD),('payload',Payload)]
u.SendInput.argtypes=[W.UINT,C.POINTER(Input),C.c_int];u.SendInput.restype=W.UINT
def mouse(flags):
 event=Input();event.kind=0;event.payload.mouse.flags=flags;assert u.SendInput(1,C.byref(event),C.sizeof(event))==1
def key(vk,up=False):
 event=Input();event.kind=1;event.payload.key=Keyboard(vk,0,2 if up else 0,0,0);assert u.SendInput(1,C.byref(event),C.sizeof(event))==1
def drag(p,shell,view,name):
 old=u.SetThreadDpiAwarenessContext(C.c_void_p(-4));u.SetWindowPos(shell,W.HWND(-1),0,0,1800,980,0x40);u.SetForegroundWindow(shell);time.sleep(.15)
 r=W.RECT();u.GetWindowRect(view,C.byref(r));start=(r.left+12,r.top+12);end=(r.right-12,r.bottom-12)
 u.SetCursorPos(*start);time.sleep(.05);under=u.WindowFromPoint(W.POINT(*start));pid=W.DWORD();u.GetWindowThreadProcessId(under,C.byref(pid));assert pid.value==p.pid,'physical mouse target belongs to another app'
 mouse(2)
 try:
  for i in range(1,17):u.SetCursorPos(round(start[0]+(end[0]-start[0])*i/16),round(start[1]+(end[1]-start[1])*i/16));time.sleep(.015)
  time.sleep(.15);screenshot(shell,OUT/name)
 finally:mouse(4);u.SetThreadDpiAwarenessContext(old)
def save_shortcut():
 key(0x11)
 try:key(ord('S'));key(ord('S'),True)
 finally:key(0x11,True)
def launch(backend,workspace,scene=None,file=None,tag='edit'):
 path=OUT/f'{backend}_{tag}.log'
 args=[str(ROOT/'build_msvc/rhi_viewer.exe'),f'--backend={backend}','--discard-on-close','--validation','--gamepad=0',f'--capture={OUT/backend}_{tag}.ppm']
 if file:args.append(str(file))
 else:args+=['--gui',f'--project={workspace}',f'--scene={scene}','--preview-yaw=0','--preview-pitch=30','--preview-distance=15','--preview-target=0,1,0']
 with path.open('w',encoding='utf-8') as log:p=subprocess.Popen(args,cwd=ROOT,stdout=log,stderr=subprocess.STDOUT,creationflags=subprocess.CREATE_NO_WINDOW)
 return p,path
def controls(p):
 shell=wait(p,lambda:find(p).get('RME_EditorSuite'),'Studio window');children=wait(p,lambda:find(p,shell) if {'RME_Gui','RME_Common_RHI'}<=find(p,shell).keys() else None,'embedded controls');gui=children['RME_Gui'];panels=wait(p,lambda:pages(gui) if len(pages(gui))==13 else None,'editor pages');return shell,gui,children['RME_Common_RHI'],panels
def close(p,shell):
 if p.poll() is None:
  u.PostMessageW(shell,0x10,0,0)
  try:p.wait(25)
  except subprocess.TimeoutExpired:p.terminate();p.wait(5);raise

results={};cursor=W.POINT();u.GetCursorPos(C.byref(cursor))
try:
 for backend in ('vulkan','d3d12'):
  workspace=Path(tempfile.mkdtemp(prefix='rme_project_desktop_'))/'中文 工作区';workspace.mkdir()
  model=workspace/'模型.obj';model.write_text('v -1 0 -1\nv 1 0 -1\nv 0 2 0\nv 0 0 1\nf 1 3 2\nf 1 4 3\nf 2 3 4\nf 1 2 4\n',encoding='utf-8')
  scene=workspace/'背景.rmscene';ref=json.dumps(str(model).replace('\\','/'),ensure_ascii=False);scene.write_text('floor 0\nbox 0 -.1 0 12 .1 12 .2 .23 .3\nmodel '+ref+' -2 0 2 1 .3 .2\nmodel '+ref+' 2 0 2 .2 .5 1\n',encoding='utf-8')
  project=workspace/'我的项目.rmeproj';other=workspace/'另存项目.rmeproj'
  p,log=launch(backend,workspace,scene);shell=None;read=lambda:log.read_text(encoding='utf-8',errors='replace')
  try:
   shell,gui,view,panels=controls(p);q=panels['placement'];click(gui,110)
   wait(p,lambda:u.SendMessageW(item(q,1200),0x18B,0,0)==2,'source scene models selectable without re-import')
   drag(p,shell,view,f'{backend}_mouse.png');wait(p,lambda:'所选 2 /' in text(item(q,1224)),'real mouse rectangle selects original models')
   # The same physical drag must still select when click-placement is enabled.
   u.SendMessageW(item(q,1209),0xF1,1,0);click(q,1209);click(q,1202);wait(p,lambda:'所选 0 /' in text(item(q,1224)),'clear selection')
   drag(p,shell,view,f'{backend}_place_mode_drag.png');wait(p,lambda:'所选 2 /' in text(item(q,1224)),'physical drag overrides placement mode')
   for i,value in enumerate((3,0,1,0,1)):write(q,1203+i,value)
   click(q,1208);wait(p,lambda:'position=3,0,1 selected=2' in read(),'source model placement commits')
   write(gui,1304,project);save_shortcut();wait(p,project.exists,'real Ctrl+S writes .rmeproj')
   wait(p,lambda:'[project] saved=' in read(),'save completed')
   assert project.read_text(encoding='utf-8').startswith('RME_PROJECT 3\n')
   # Add a third actor, save as a second project, then open the first in place.
   a=panels['assets'];click(gui,104);write(a,601,model);click(a,603);wait(p,lambda:u.SendMessageW(item(q,1200),0x18B,0,0)==3,'new actor after save')
   write(gui,1304,other);click(gui,1300);wait(p,other.exists,'typed alternate save target written');wait(p,lambda:'另存项目.rmeproj' in text(shell),'project title reflects saved file')
   write(gui,1304,project);click(gui,1302);wait(p,lambda:'[project] opened=' in read(),'project opens in current process');wait(p,lambda:u.SendMessageW(item(q,1200),0x18B,0,0)==2,'opening restores saved scene without duplicates')
   click(gui,110);wait(p,lambda:abs(float(text(item(q,1203)))-3)<.0001,'saved object pivot restored')
   bad=workspace/'损坏.rmeproj';bad.write_text('RME_PROJECT 99\n',encoding='utf-8');write(gui,1304,bad);click(gui,1302);wait(p,lambda:'项目格式或版本无效' in text(item(gui,500)),'invalid open reports error');assert u.SendMessageW(item(q,1200),0x18B,0,0)==2
   screenshot(shell,OUT/f'{backend}_project.png');close(p,shell);assert p.returncode==0,read()[-3000:];assert 'validationErrors=0' in read(),read()[-3000:]
   Image.open(OUT/f'{backend}_edit.ppm').save(OUT/f'{backend}_scene.png')
  finally:
   if shell:close(p,shell)
   elif p.poll() is None:p.terminate();p.wait(5)
  # Positional filename is the same launch contract used by Windows association.
  p,log=launch(backend,workspace,file=project,tag='reopen');shell=None
  try:
   shell,gui,view,panels=controls(p);q=panels['placement'];wait(p,lambda:'[project] opened=' in log.read_text(encoding='utf-8',errors='replace'),'positional project filename opens');wait(p,lambda:u.SendMessageW(item(q,1200),0x18B,0,0)==2,'restored actors after restart');click(gui,110);wait(p,lambda:abs(float(text(item(q,1203)))-3)<.0001,'positions survive restart');close(p,shell);payload=log.read_text(encoding='utf-8',errors='replace');assert p.returncode==0,payload;assert 'validationErrors=0' in payload,payload;assert int(re.search(r'\[RHI\] frames=(\d+)',payload)[1])>=1,'closing a capture request before its first frame must still render a frame';Image.open(OUT/f'{backend}_reopen.ppm').verify()
  finally:
   if shell:close(p,shell)
   elif p.poll() is None:p.terminate();p.wait(5)
  results[backend]=dict(workspace=str(workspace),project=str(project),real_mouse=True,drag_in_placement_mode=True,source_scene_models=True,ctrl_s=True,save_as=True,open_in_place=True,restart=True,invalid_open_preserves_scene=True,validation_errors=0)
finally:
 key(0x11,True);mouse(4);u.SetCursorPos(cursor.x,cursor.y)
(OUT/'report.json').write_text(json.dumps(results,ensure_ascii=False,indent=2)+'\n',encoding='utf-8');print(json.dumps(results,ensure_ascii=False,indent=2))
