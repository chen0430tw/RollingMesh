"""Actual GPU eager/stream equivalence and in-flight eviction/reload on both RHIs."""
from pathlib import Path
import ctypes as C
import ctypes.wintypes as W
import json
import re
import subprocess
import time
from PIL import Image, ImageChops, ImageStat

ROOT=Path(__file__).resolve().parents[1]
OUT=ROOT/'out/profiling/stream';OUT.mkdir(parents=True,exist_ok=True)
EXE=ROOT/'build_msvc/rhi_viewer.exe'
FLAGS=getattr(subprocess,'CREATE_NO_WINDOW',0)
u=C.windll.user32
u.SendMessageW.argtypes=[W.HWND,W.UINT,W.WPARAM,W.LPARAM]
u.PostMessageW.argtypes=[W.HWND,W.UINT,W.WPARAM,W.LPARAM]
callback=C.WINFUNCTYPE(W.BOOL,W.HWND,W.LPARAM)

def read(p):return p.read_text(encoding='utf-8',errors='replace') if p.exists() else ''
def result(log):
 matches=re.findall(r'\[stream-result\] ([^\r\n]+)',read(log))
 assert matches,read(log)
 return {k:int(v) for k,v in re.findall(r'(\w+)=(\d+)',matches[-1])}
def launch(args,name):
 path=OUT/f'{name}.log'
 with path.open('w',encoding='utf-8') as log:
  p=subprocess.Popen([str(EXE),*args],cwd=ROOT,stdout=log,stderr=subprocess.STDOUT,creationflags=FLAGS)
 return p,path
def wait(p,condition,label,seconds=30):
 end=time.monotonic()+seconds
 while time.monotonic()<end:
  value=condition()
  if value:return value
  if p.poll() is not None:raise RuntimeError(f'{label}: exited {p.returncode}: {read(OUT/(label+".log"))[-1500:]}')
  time.sleep(.03)
 raise RuntimeError(label+': deadline')
def finish(p,log):
 assert p.wait(timeout=40)==0,read(log)[-4000:]
 assert 'validationErrors=0' in read(log),read(log)[-4000:]
def window(p,cls='RME_Preview'):
 found=[]
 @callback
 def enum(h,_):
  pid=W.DWORD();u.GetWindowThreadProcessId(h,C.byref(pid));name=C.create_unicode_buffer(96);u.GetClassNameW(h,name,96)
  if pid.value==p.pid and name.value==cls:found.append(h)
  return True
 u.EnumWindows(enum,0)
 return found[0] if found else None
def xy(x,y):return (x&65535)|((y&65535)<<16)
def pan(h,a,b):
 u.SendMessageW(h,0x207,0x10,xy(a,150));u.SendMessageW(h,0x200,0x10,xy(b,150));u.SendMessageW(h,0x208,0,xy(b,150))

report={}
for backend in ('vulkan','d3d12'):
 common=[f'--backend={backend}','--hidden','--validation','--gamepad=0']
 for streaming in (False,True):
  label=f'{backend}_{"stream" if streaming else "eager"}';capture=OUT/f'{label}.ppm'
  p,log=launch([*common,'--frames=300',f'--capture={capture}',*(['--stream','--stream-report']if streaming else[])],label)
  try:finish(p,log)
  finally:
   if p.poll() is None:p.terminate();p.wait(5)
  Image.open(capture).save(OUT/f'{label}.png')
  if streaming:
   stats=result(log);assert stats['uploaded']==6 and stats['resident']==6 and stats['failed']==0,stats
   assert stats['max_uploads']==1 and stats['gpu_peak']<=256*1048576 and stats['ready_peak']<=128*1048576,stats
   assert stats['oversized']>=1,stats
   report[f'{backend}_stream']=stats
 a=Image.open(OUT/f'{backend}_eager.ppm');b=Image.open(OUT/f'{backend}_stream.ppm')
 error=max(ImageStat.Stat(ImageChops.difference(a,b)).mean)
 assert error<.1,f'{backend} eager/stream image error {error}'
 report[f'{backend}_image_mae']=error
 # Use an owned CC0 triangle fixture to test GPU unload/reload without external assets.
 model=OUT/'fixture.obj';model.write_text('v -1 0 0\nv 1 0 0\nv 0 2 0\nf 1 2 3\n',encoding='utf-8')
 scene=OUT/'fixture.rmscene';scene.write_text(f'floor 0\nspawn 0 0\nbox 0 -0.1 0 40 .1 40 .2 .3 .4\nmodel "{model.as_posix()}" 0 0 2 1 .5 .2\n',encoding='utf-8')
 label=f'{backend}_reload'
 p,log=launch([*[a for a in common if a!='--hidden'],'--stream','--stream-report','--stream-radius=5','--stream-unload-radius=7',
               f'--scene={scene}'],label)
 try:
  wait(p,lambda:'[stream] uploaded=0' in read(log),label)
  h=wait(p,lambda:window(p,'RME_Common_RHI'),label)
  u.SetForegroundWindow(h);time.sleep(.05)
  pan(h,20,2200)
  wait(p,lambda:'[stream] evicted=0' in read(log),label)
  pan(h,2200,20)
  wait(p,lambda:read(log).count('[stream] uploaded=0')>=2,label)
  main=wait(p,lambda:window(p,'RME_Common_RHI'),label);u.PostMessageW(main,0x10,0,0)
  finish(p,log)
  stats=result(log);assert stats['evicted']>=1 and stats['uploaded']>=2 and stats['failed']==0,stats
  report[f'{backend}_reload']=stats
 finally:
  if p.poll() is None:
   main=window(p,'RME_Common_RHI')
   if main:u.PostMessageW(main,0x10,0,0)
   try:p.wait(5)
   except subprocess.TimeoutExpired:p.terminate();p.wait(5)
 # A budget below the 4K character footprint suppresses it, rather than exceeding the pool.
 label=f'{backend}_budget';p,log=launch([*common,'--frames=200','--stream','--stream-report','--stream-budget-mb=8'],label)
 try:finish(p,log)
 finally:
  if p.poll() is None:p.terminate();p.wait(5)
 stats=result(log);assert stats['suppressed']>=1 and stats['gpu_peak']<=8*1048576 and stats['failed']==0,stats
 report[f'{backend}_budget']=stats
 (OUT/'report.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
 print(backend,'streaming, image equivalence, GPU eviction/reload and budget: passed',flush=True)
print(json.dumps(report,indent=2))
