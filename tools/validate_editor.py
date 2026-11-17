"""Exercise editor controls against real Vulkan and D3D12 viewers."""
from pathlib import Path
import ctypes as C
import ctypes.wintypes as W
import subprocess,time,re,json,tempfile
from PIL import ImageGrab,Image
ROOT=Path(__file__).resolve().parents[1]
OUT=ROOT/'out/profiling/editor';OUT.mkdir(parents=True,exist_ok=True)
u=C.windll.user32;u.SetProcessDPIAware()
u.SendMessageW.argtypes=[W.HWND,W.UINT,W.WPARAM,W.LPARAM];u.SendMessageW.restype=W.LPARAM
u.GetDlgItem.argtypes=[W.HWND,C.c_int];u.GetDlgItem.restype=W.HWND
u.PostMessageW.argtypes=[W.HWND,W.UINT,W.WPARAM,W.LPARAM]
u.GetParent.argtypes=[W.HWND];u.GetParent.restype=W.HWND
u.GetWindowRect.argtypes=[W.HWND,C.POINTER(W.RECT)]
u.SetWindowPos.argtypes=[W.HWND,W.HWND,C.c_int,C.c_int,C.c_int,C.c_int,W.UINT]
callback=C.WINFUNCTYPE(W.BOOL,W.HWND,W.LPARAM)
def text(h):
 n=u.SendMessageW(h,14,0,0)+1;b=C.create_unicode_buffer(n);u.SendMessageW(h,13,n,C.cast(b,C.c_void_p).value);return b.value
def item(h,id):
 v=u.GetDlgItem(h,id);assert v,f'control {id}';return v
def write(h,id,value):
 b=C.create_unicode_buffer(str(value));assert u.SendMessageW(item(h,id),12,0,C.cast(b,C.c_void_p).value)
def click(h,id):u.SendMessageW(h,0x111,id,0)
def windows(p):
 out={}
 @callback
 def enum(h,_):
  pid=W.DWORD();u.GetWindowThreadProcessId(h,C.byref(pid));b=C.create_unicode_buffer(100);u.GetClassNameW(h,b,100)
  if pid.value==p.pid:out[b.value]=h
  return True
 u.EnumWindows(enum,0);return out
def panels(root):
 out={}
 @callback
 def enum(h,_):
  b=C.create_unicode_buffer(100);u.GetClassNameW(h,b,100)
  if b.value=='RME_GuiFrame' and u.GetParent(h)==root:out[text(h)]=h
  return True
 u.EnumChildWindows(root,enum,0);return out
def wait(p,fn,label):
 end=time.monotonic()+35
 while time.monotonic()<end:
  v=fn()
  if v:return v
  if p.poll() is not None:raise RuntimeError(f'{label}: process exit {p.returncode}')
  time.sleep(.03)
 raise RuntimeError(label+': timeout')
def screenshot(h,name):
 u.SetWindowPos(h,W.HWND(-1),10,10,1000,755,0x40);time.sleep(.15)
 r=W.RECT();u.GetWindowRect(h,C.byref(r));ImageGrab.grab(bbox=(r.left,r.top,r.right,r.bottom)).save(OUT/name)
 u.SetWindowPos(h,W.HWND(-2),0,0,0,0,0x1|0x2|0x10)

results={}
for backend in ('vulkan','d3d12'):
 project=Path(tempfile.mkdtemp(prefix='rme_editor_gui_'))
 source=project/'资产模型.obj';source.write_text('v -1 0 -1\nv 1 0 -1\nv 0 2 0\nv 0 0 1\nf 1 3 2\nf 1 4 3\nf 2 3 4\nf 1 2 4\n',encoding='utf-8')
 plugin=project/'GuiTest.cs';plugin.write_text('using Rme;namespace Rme {public static class RigScript {static bool once;public static void Update(float t,float dt){Native.RotateZ(0,10);if(!once){Native.Log("editor-plugin-live");once=true;}}}}',encoding='utf-8')
 log=OUT/f'{backend}.log'
 with log.open('w',encoding='utf-8') as f:
  p=subprocess.Popen([str(ROOT/'build_msvc/rhi_viewer.exe'),f'--backend={backend}','--gui','--discard-on-close','--gui-floating','--gui-report',f'--project={project}','--validation','--gamepad=0',f'--capture={OUT/backend}.ppm'],cwd=ROOT,stdout=f,stderr=subprocess.STDOUT,creationflags=subprocess.CREATE_NO_WINDOW)
 read=lambda:log.read_text(encoding='utf-8',errors='replace')
 try:
  root=wait(p,lambda:windows(p).get('RME_Gui'),'editor root');pages=wait(p,lambda:panels(root) if len(panels(root))==13 else None,'nine editor panels')
  a,m,anim,particles,files,plugins=[pages[k] for k in ('assets','materials','motion','particles','project','plugins')]
  before_assets=u.SendMessageW(item(a,600),0x18B,0,0)
  click(root,104);write(a,601,source);click(a,603);wait(p,lambda:'[editor-model] loaded=' in read(),'Unicode model GPU upload')
  assert u.SendMessageW(item(a,600),0x18B,0,0)==before_assets+1
  screenshot(root,f'{backend}_assets.png')
  click(root,105)
  for id,value in ((703,.12),(704,.8),(705,.2),(706,.7),(707,.3)):write(m,id,value)
  click(m,710);wait(p,lambda:'[editor-material] applied metallic=0.7' in read(),'material GPU override')
  click(m,711);wait(p,lambda:(project/'Materials/Default.rmemat').exists(),'material persistence')
  write(m,700,project/'Materials/Default.rmemat');click(m,702)
  wait(p,lambda:'[editor-material] imported=' in read(),'material import')
  screenshot(root,f'{backend}_materials.png')
  click(root,104);write(a,601,ROOT/'vulkan/assets/MMD/Gene/Gene_light.pmx');click(a,603)
  wait(p,lambda:u.SendMessageW(item(anim,807),0x146,0,0)>0,'runtime MMD import exposes bones')
  click(root,106);write(anim,801,ROOT/'vulkan/assets/MMD/Gene/motion/01_happy.vmd');click(anim,803)
  wait(p,lambda:'[editor-motion] loaded=' in read(),'VMD import')
  write(anim,805,0);click(anim,806);wait(p,lambda:'[editor-motion] seek=0' in read(),'timeline seek')
  u.SendMessageW(item(anim,807),0x14E,0,0)
  write(anim,814,3);write(anim,808,0);write(anim,809,0);write(anim,810,0);click(anim,811)
  wait(p,lambda:'[editor-motion] keys=1' in read(),'first bone key')
  write(anim,805,1);write(anim,810,40);click(anim,811);wait(p,lambda:'[editor-motion] keys=2' in read(),'second bone key')
  click(anim,815);wait(p,lambda:(project/'Motions/Edited.rmeanim').exists(),'animation persistence')
  write(anim,805,.5);click(anim,806);wait(p,lambda:'[editor-motion] seek=0.5' in read(),'interpolated pose scrub')
  screenshot(root,f'{backend}_motion.png')
  # Runtime checks require the GUI to expose pose data, not only queued actions.
  assert u.SendMessageW(item(anim,813),0x18B,0,0)==2
  write(anim,801,project/'Motions/Edited.rmeanim');click(anim,803)
  wait(p,lambda:'Edited.rmeanim' in read(),'animation reload')
  click(root,107);u.SendMessageW(item(particles,901),0xF1,1,0)
  write(particles,902,1500);write(particles,903,-5);click(particles,908)
  wait(p,lambda:'[editor-particles] enabled=1 rate=1500' in read(),'GPU particle reconfiguration')
  wait(p,lambda:re.search(r'ticks [1-9]',text(item(particles,900))),'GPU simulation advances')
  click(particles,909);wait(p,lambda:'[editor-particles] reset' in read(),'particle reset')
  screenshot(root,f'{backend}_particles.png')
  click(root,108);click(files,1001);assert u.SendMessageW(item(files,1000),0x1105,0,0)>=8
  screenshot(root,f'{backend}_project.png')
  click(root,109);write(plugins,1104,plugin);click(plugins,1106)
  wait(p,lambda:'[editor-plugin] installed=' in read(),'plugin install')
  assert u.SendMessageW(item(plugins,1100),0x18B,0,0)==3
  u.SendMessageW(item(plugins,1100),0x186,2,0);click(plugins,1101)
  wait(p,lambda:'editor-plugin-live' in text(item(plugins,1107)),'Mono plugin controls real model')
  screenshot(root,f'{backend}_plugins.png')
  click(plugins,1102);wait(p,lambda:'已停用' in text(item(plugins,1107)),'Mono plugin stop')
  write(anim,805,.5);click(anim,806)
  rs=pages['spectrum'];click(root,111);u.SendMessageW(item(rs,1400),0x14E,1,0);click(rs,1420);click(rs,1418)
  wait(p,lambda:'[spectrum] enabled=1 mode=2' in read(),'MMD and particles RS composition')
  saved=project/'Character.rmeproj';write(root,1304,saved);click(root,1300);wait(p,saved.exists,'character project save')
  alias=project/'RestoredCharacter.rmeproj';alias.write_bytes(saved.read_bytes())
  u.SendMessageW(item(plugins,1100),0x186,0,0);click(plugins,1102)
  wait(p,lambda:'[editor-particles] enabled=0' in read(),'builtin particles plugin disable')
  write(root,1304,alias);click(root,1302);wait(p,lambda:'[project] opened=' in read(),'character project reopens')
  wait(p,lambda:u.SendMessageW(item(anim,813),0x18B,0,0)==2,'project restores unsaved keys')
  wait(p,lambda:'0.500000' in text(item(anim,800)),'project restores scrub time')
  wait(p,lambda:'运行中' in text(item(particles,900)),'project restores particles')
  wait(p,lambda:u.SendMessageW(item(rs,1401),0xF0,0,0)==1,'character spectrum restored')
  assert u.SendMessageW(item(rs,1400),0x147,0,0)==1
  screenshot(root,f'{backend}_spectrum.png')
  medium=pages['medium'];click(root,113);u.SendMessageW(item(medium,1600),0xF1,1,0);write(medium,1601,8);write(medium,1606,3);write(medium,1611,16);click(medium,1612)
  wait(p,lambda:'[DPFMS] samples=64' in read(),'MMD builds live density field')
  write(anim,805,2);click(anim,806);wait(p,lambda:'[editor-motion] seek=2' in read(),'deformed MMD medium follows pose')
  screenshot(root,f'{backend}_mmd_medium.png')
  u.SendMessageW(item(medium,1600),0xF1,0,0);click(medium,1612)
  # A user error must leave the editor alive and its project intact.
  click(root,104);write(a,601,project/'missing.obj');click(a,603)
  wait(p,lambda:'[gui-error]' in read(),'invalid import feedback')
  u.PostMessageW(windows(p)['RME_Common_RHI'],0x10,0,0);assert p.wait(25)==0,read()[-4000:]
  data=read();assert 'validationErrors=0' in data and '[gui] frames=13' in data,data[-4000:]
  Image.open(OUT/f'{backend}.ppm').save(OUT/f'{backend}_scene.png')
  results[backend]=dict(project=str(project),panels=len(pages),spectrum_composition=True,mmd_medium=True,assets=True,material=True,motion_keys=True,particles=True,project_tree=True,mono_plugin=True,character_project_restore=True,validation_errors=0)
 finally:
  if p.poll() is None:
   main=windows(p).get('RME_Common_RHI')
   if main:u.PostMessageW(main,0x10,0,0)
   try:p.wait(5)
   except subprocess.TimeoutExpired:p.terminate();p.wait(5)
(OUT/'report.json').write_text(json.dumps(results,indent=2)+'\n',encoding='utf-8')
print(json.dumps(results,indent=2))
