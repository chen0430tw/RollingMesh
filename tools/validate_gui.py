"""Drive actual native controls and verify their effect on the two engine backends."""
from pathlib import Path
import ctypes as C
import ctypes.wintypes as W
import json
import re
import subprocess
import time
from PIL import ImageGrab,Image

ROOT=Path(__file__).resolve().parents[1]
OUT=ROOT/'out/profiling/gui';OUT.mkdir(parents=True,exist_ok=True)
u=C.windll.user32;u.SetProcessDPIAware()
u.SendMessageW.argtypes=[W.HWND,W.UINT,W.WPARAM,W.LPARAM];u.SendMessageW.restype=W.LPARAM
u.PostMessageW.argtypes=[W.HWND,W.UINT,W.WPARAM,W.LPARAM]
u.GetDlgItem.argtypes=[W.HWND,C.c_int];u.GetDlgItem.restype=W.HWND
u.GetParent.argtypes=[W.HWND];u.GetParent.restype=W.HWND
u.SetWindowTextW.argtypes=[W.HWND,W.LPCWSTR]
u.GetWindowRect.argtypes=[W.HWND,C.POINTER(W.RECT)]
u.SetWindowPos.argtypes=[W.HWND,W.HWND,C.c_int,C.c_int,C.c_int,C.c_int,W.UINT]
callback=C.WINFUNCTYPE(W.BOOL,W.HWND,W.LPARAM)

def read(path):return path.read_text(encoding='utf-8',errors='replace') if path.exists() else ''
def caption(h):
 size=u.SendMessageW(h,0x000E,0,0)+1
 value=C.create_unicode_buffer(size)
 u.SendMessageW(h,0x000D,size,C.cast(value,C.c_void_p).value)
 return value.value
def child(h,id):
 value=u.GetDlgItem(h,id);assert value,f'missing control {id}';return value
def command(h,id):u.SendMessageW(h,0x111,id,0)
def write(h,id,value):
 text=C.create_unicode_buffer(value)
 assert u.SendMessageW(child(h,id),0x000C,0,C.cast(text,C.c_void_p).value)
def wait(processes,predicate,label,seconds=30):
 end=time.monotonic()+seconds
 while time.monotonic()<end:
  value=predicate()
  if value:return value
  for p in processes:
   if p.poll() is not None:raise RuntimeError(f'{label}: process {p.pid} exited {p.returncode}')
  time.sleep(.03)
 raise RuntimeError(label+': deadline')
def windows(p):
 found={}
 @callback
 def enum(h,_):
  pid=W.DWORD();u.GetWindowThreadProcessId(h,C.byref(pid));name=C.create_unicode_buffer(96);u.GetClassNameW(h,name,96)
  if pid.value==p.pid:found[name.value]=h
  return True
 u.EnumWindows(enum,0);return found
def frames(root):
 found={}
 @callback
 def enum(h,_):
  name=C.create_unicode_buffer(96);u.GetClassNameW(h,name,96)
  if name.value=='RME_GuiFrame' and u.GetParent(h)==root:found[caption(h)]=h
  return True
 u.EnumChildWindows(root,enum,0);return found
def launch(backend):
 path=OUT/f'{backend}.log'
 with path.open('w',encoding='utf-8') as f:
  p=subprocess.Popen([str(ROOT/'build_msvc/rhi_viewer.exe'),f'--backend={backend}','--gui','--discard-on-close','--gui-floating','--gui-report',
      '--stream','--stream-report','--clock-report','--net-report','--gamepad=0','--validation',
      f'--capture={OUT/backend}.ppm'],cwd=ROOT,stdout=f,stderr=subprocess.STDOUT,
      creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0))
 return p,path
def screenshot(root,name):
 u.SetWindowPos(root,W.HWND(-1),10,10,1000,755,0x0040);time.sleep(.12)
 rect=W.RECT();u.GetWindowRect(root,C.byref(rect));ImageGrab.grab(bbox=(rect.left,rect.top,rect.right,rect.bottom)).save(OUT/f'{name}.png')
 u.SetWindowPos(root,W.HWND(-2),0,0,0,0,0x0001|0x0002|0x0010)
def players(frame):
 match=re.search(r'当前玩家数\s+(\d+)',caption(child(frame,400)))
 return int(match[1]) if match else -1
def world(frame):
 match=re.search(r'世界时间\s+([0-9.]+)',caption(child(frame,200)))
 return float(match[1]) if match else None

processes=[];report={}
try:
 host,hostlog=launch('vulkan');processes.append(host)
 root=wait(processes,lambda:windows(host).get('RME_Gui'),'Vulkan GUI creation')
 pages=wait(processes,lambda:frames(root) if len(frames(root))==13 else None,'three native frames')
 assert set(pages)=={'world','stream','network','assets','materials','motion','particles','project','plugins','placement','spectrum','lights','medium'}
 w,s,n=pages['world'],pages['stream'],pages['network']
 wait(processes,lambda:read(hostlog).count('[stream] uploaded=')>=6,'initial streamed scene')
 write(w,201,'0.5');command(w,202)
 wait(processes,lambda:'[gui-action] scale=0.5' in read(hostlog),'GUI changes actual time scale')
 command(w,203)
 wait(processes,lambda:'继续' in caption(child(w,203)),'GUI pauses world')
 frozen=world(w);time.sleep(.3);assert world(w)==frozen,'world kept advancing while paused'
 command(w,203);wait(processes,lambda:'暂停' in caption(child(w,203)),'GUI resumes world')
 time.sleep(.25);assert world(w)>frozen
 write(w,201,'9');command(w,202)
 wait(processes,lambda:'倍率范围' in caption(child(root,500)),'invalid scale feedback')
 assert 'scale=9' not in read(hostlog)
 write(w,201,'0.5');command(w,202)
 command(root,102);write(s,301,'2');write(s,302,'3');command(s,303)
 wait(processes,lambda:'[gui-action] range=2,3' in read(hostlog) and '[stream] evicted=' in read(hostlog),'GUI radius unloads actual assets')
 write(s,301,'25');write(s,302,'35');command(s,303)
 wait(processes,lambda:read(hostlog).count('[stream] uploaded=')>=10,'GUI radius reloads assets')
 screenshot(root,'stream_panel')
 command(root,101);command(w,204);command(w,205)
 wait(processes,lambda:windows(host).get('RME_Preview'),'GUI opens GPU preview')
 screenshot(root,'world_panel')
 u.SendMessageW(root,0x10,0,0);assert not u.IsWindowVisible(root) and host.poll() is None
 main=windows(host)['RME_Common_RHI'];u.PostMessageW(main,0x100,0x77,0);u.PostMessageW(main,0x101,0x77,0)
 wait(processes,lambda:u.IsWindowVisible(root),'F8 reopens hidden GUI')
 command(root,103);write(n,401,'invalid');command(n,402)
 wait(processes,lambda:'[gui-error]' in read(hostlog),'connection input validation')
 write(n,401,'127.0.0.1:0');command(n,403)
 match=wait(processes,lambda:re.search(r'\[gui-network\] host=127\.0\.0\.1:(\d+)',read(hostlog)),'GUI opens ENet room')
 port=match[1];wait(processes,lambda:players(n)==1,'local host joins room')
 client,clientlog=launch('d3d12');processes.append(client)
 clientroot=wait(processes,lambda:windows(client).get('RME_Gui'),'D3D12 GUI creation')
 clientpages=wait(processes,lambda:frames(clientroot) if len(frames(clientroot))==13 else None,'client child frames')
 cw,cn=clientpages['world'],clientpages['network'];command(clientroot,103)
 write(cn,401,f'127.0.0.1:{port}');command(cn,402)
 wait(processes,lambda:players(n)==2 and players(cn)==2,'two GUIs drive real ENet connection')
 wait(processes,lambda:not u.IsWindowEnabled(child(cw,202)),'client clock is read-only')
 screenshot(clientroot,'network_panel')
 command(cn,404);wait(processes,lambda:'[gui-network] left' in read(clientlog) and players(n)==1,'GUI leaves room and remote actor is removed')
 wait(processes,lambda:u.IsWindowEnabled(child(cw,202)),'offline clock control restored')
 # Rejoin through the same widgets to exercise lifecycle/reuse.
 command(cn,402);wait(processes,lambda:players(n)==2 and players(cn)==2,'GUI reconnect')
 for p,path in ((client,clientlog),(host,hostlog)):
  main=wait([p],lambda:windows(p).get('RME_Common_RHI'),'owned main window');u.PostMessageW(main,0x10,0,0)
  assert p.wait(timeout=20)==0,read(path)[-4000:]
  data=read(path)
  assert 'validationErrors=0' in data and '[gui] frames=13' in data and '[net-result] max_players=2' in data,data[-4000:]
  Image.open(OUT/('d3d12.ppm' if p==client else 'vulkan.ppm')).save(OUT/('d3d12_scene.png' if p==client else 'vulkan_scene.png'))
  time.sleep(.15)
 report=dict(frames=['world','stream','network','assets','materials','motion','particles','project','plugins','placement','spectrum'],time_controls=True,stream_range_reload=True,preview=True,
             hide_reopen=True,enet_host_join_leave_rejoin=True,client_clock_readonly=True,vulkan_validation_errors=0,d3d12_validation_errors=0)
 (OUT/'report.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
 print(json.dumps(report,indent=2))
finally:
 for p in processes:
  if p.poll() is None:
   main=windows(p).get('RME_Common_RHI')
   if main:u.PostMessageW(main,0x10,0,0)
 for p in processes:
  if p.poll() is None:
   try:p.wait(timeout=5)
   except subprocess.TimeoutExpired:p.terminate();p.wait(5)
