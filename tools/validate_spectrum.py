"""Exercise native RS controls, GPU images and project restoration on both RHIs."""
from pathlib import Path
import tempfile,time,json,sys,subprocess
from PIL import ImageChops,ImageStat
from validate_suite import u,item,text,write,click,wait,screenshot,ROOT,find,pages
OUT=ROOT/'out/profiling/spectrum';OUT.mkdir(parents=True,exist_ok=True)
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
def difference(a,b):return sum(ImageStat.Stat(ImageChops.difference(a.convert('RGB'),b.convert('RGB'))).mean)/3
def main():
 report={}
 for backend in ('vulkan','d3d12'):
  workspace=Path(tempfile.mkdtemp(prefix='rme_spectrum_'));scene=workspace/'scene.rmscene'
  scene.write_text('floor 0\nspawn 0 5\nbox 0 -.1 0 8 .1 8 .18 .20 .25\nbox -2 1 0 .9 1 .9 .85 .12 .08\nbox 0 1 0 .9 1 .9 .12 .75 .18\nbox 2 1 0 .9 1 .9 .08 .18 .85\n',encoding='utf-8')
  p,log=launch(backend,workspace,scene,tag='spectrum')
  try:
   shell,gui,view,panels=controls(p);rs=panels['spectrum']
   click(gui,101);write(panels['world'],201,0);click(panels['world'],202);click(gui,111)
   u.SetForegroundWindow(shell);time.sleep(.25)
   def capture(name):
    time.sleep(.2);path=OUT/f'{backend}_{name}.png';screenshot(view,path)
    from PIL import Image
    return Image.open(path).copy()
   original=capture('original');errors={}
   for mode in range(1,7):
    u.SendMessageW(item(rs,1400),0x14E,mode-1,0);click(rs,1420)
    wait(p,lambda:f'mode={mode} blend=1' in log.read_text(encoding='utf-8',errors='replace'),'mode applies')
    image=capture(f'rs{mode}');errors[mode]=round(difference(original,image),4)
   assert errors[1]>1 and errors[2]>1 and errors[3]>1 and errors[5]>.1,errors
   assert errors[4]<.2 and errors[6]<.2,errors
   u.SendMessageW(item(rs,1400),0x14E,1,0);click(rs,1420);click(rs,1418)
   cool=capture('cool_palette');assert difference(original,cool)>2
   write(rs,1402,0);click(rs,1415);zero=capture('zero_blend');assert difference(original,zero)<.2
   bar=item(rs,1700);u.SendMessageW(bar,0x405,1,750);u.SendMessageW(rs,0x114,5,bar)
   wait(p,lambda:abs(float(text(item(rs,1402)))-.75)<1e-5,'slider updates input text');slid=capture('slider_preview');assert difference(original,slid)>2
   red=item(rs,1710);u.SendMessageW(red,0x405,1,200);u.SendMessageW(rs,0x114,5,red);wait(p,lambda:text(item(rs,1409)).startswith('#C8'),'RGB slider updates hex')
   write(rs,1402,.65);write(rs,1409,'#102030');assert u.SendMessageW(bar,0x400,0,0)==650;click(rs,1415)
   file=workspace/'Spectrum.rmeproj';write(gui,1304,file);click(gui,1300);wait(p,file.exists,'saved spectrum project')
   payload=file.read_text(encoding='utf-8');assert payload.startswith('RME_PROJECT 3\n')
   click(rs,1416);wait(p,lambda:u.SendMessageW(item(rs,1401),0xF0,0,0)==0,'reset original')
   alias=workspace/'SavedSpectrum.rmeproj';alias.write_text(payload,encoding='utf-8')
   write(gui,1304,alias);click(gui,1302)
   wait(p,lambda:'[project] opened=' in log.read_text(encoding='utf-8',errors='replace'),'open spectrum project')
   wait(p,lambda:u.SendMessageW(item(rs,1401),0xF0,0,0)==1,'restored enabled')
   assert u.SendMessageW(item(rs,1400),0x147,0,0)==1
   assert abs(float(text(item(rs,1402)))-.65)<.0001
   assert text(item(rs,1409))=='#102030'
   capture('restored');close(p,shell)
   assert p.returncode==0
   assert 'validationErrors=0' in log.read_text(encoding='utf-8',errors='replace')
  finally:
   if p.poll() is None:close(p,shell)
  p,log=launch(backend,workspace,file=file,tag='spectrum_restart')
  try:
   shell,gui,view,panels=controls(p);rs=panels['spectrum']
   wait(p,lambda:'[project] opened=' in log.read_text(encoding='utf-8',errors='replace'),'restart saved spectrum')
   assert u.SendMessageW(item(rs,1400),0x147,0,0)==1
   assert abs(float(text(item(rs,1402)))-.65)<.0001
   assert text(item(rs,1409))=='#102030'
   close(p,shell);assert p.returncode==0
   assert 'validationErrors=0' in log.read_text(encoding='utf-8',errors='replace')
  finally:
   if p.poll() is None:close(p,shell)
  report[backend]={'mode_image_differences':errors,'palette':True,'zero_blend_identity':True,'project_restore':True,'restart':True,'validation_errors':0}
 (OUT/'report.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
 print(json.dumps(report,indent=2))
if __name__=='__main__':main()
