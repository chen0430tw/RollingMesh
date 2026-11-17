"""Dual-RHI optical medium and editable-light integration tests."""
from pathlib import Path
import subprocess,tempfile,time,json,math
from validate_spectrum import controls,close,difference
from validate_suite import ROOT,u,item,write,click,wait,screenshot,text
from PIL import Image
OUT=ROOT/'out/profiling/optics';OUT.mkdir(parents=True,exist_ok=True)
def main():
 results={}
 for backend in ('vulkan','d3d12'):
  workspace=Path(tempfile.mkdtemp(prefix='rme_optics_'));scene=workspace/'scene.rmscene';obj=workspace/'Sphere.obj'
  scene.write_text('floor 0\nspawn 0 5\nbox 0 -.1 0 6 .1 6 .3 .32 .35\nbox -1 1 -2 .9 1 .1 .9 .12 .08\nbox 1 1 -2 .9 1 .1 .08 .2 .9\n',encoding='utf-8')
  lines=[];slices=24;rings=12
  for j in range(rings+1):
   a=math.pi*j/rings
   for i in range(slices):
    b=math.tau*i/slices;lines.append(f'v {math.sin(a)*math.cos(b)} {math.cos(a)+1} {math.sin(a)*math.sin(b)}')
  for j in range(rings):
   for i in range(slices):
    a=j*slices+i+1;b=j*slices+(i+1)%slices+1;c=a+slices;d=b+slices
    if j>0:lines.append(f'f {a} {b} {c}')
    if j<rings-1:lines.append(f'f {b} {d} {c}')
  obj.write_text('\n'.join(lines),encoding='utf-8');log=OUT/f'{backend}.log'
  args=[str(ROOT/'build_msvc/rhi_viewer.exe'),f'--backend={backend}','--gui','--validation','--discard-on-close','--gamepad=0',f'--project={workspace}',f'--scene={scene}','--preview-yaw=0','--preview-pitch=10','--preview-distance=6','--preview-target=0,1,0',f'--capture={OUT/backend}.ppm']
  with log.open('w',encoding='utf-8')as f:p=subprocess.Popen(args,cwd=ROOT,stdout=f,stderr=subprocess.STDOUT,creationflags=subprocess.CREATE_NO_WINDOW)
  read=lambda:log.read_text(encoding='utf-8',errors='replace')
  try:
   shell,gui,view,panels=controls(p);a=panels['assets'];light=panels['lights'];medium=panels['medium']
   click(gui,104);write(a,601,obj);click(a,603);wait(p,lambda:'[editor-model] loaded=' in read(),'sphere mesh loads')
   def capture(tag):
    u.SetForegroundWindow(shell);time.sleep(.25);path=OUT/f'{backend}_{tag}.png';screenshot(view,path);return Image.open(path).copy()
   baseline=capture('sun');click(gui,112);write(light,1515,0);write(light,1517,0);click(light,1518)
   wait(p,lambda:'ambient=0' in read(),'zero illumination');dark=capture('dark')
   click(light,1501);wait(p,lambda:'lights=2' in read(),'point light added')
   u.SendMessageW(item(light,1500),0x186,1,0);u.SendMessageW(light,0x111,1500|(1<<16),0)
   for control,value in ((1506,0),(1507,3),(1508,3),(1515,80),(1516,20),(1517,.04)):write(light,control,value)
   click(light,1518);wait(p,lambda:'ambient=0.04' in read(),'point light configured');lit=capture('point')
   assert difference(dark,lit)>1,(backend,difference(dark,lit))
   click(gui,113);u.SendMessageW(item(medium,1600),0xF1,1,0)
   values=[8,1,0,0,.3,0,0,0,0,0,32]
   for i,v in enumerate(values):write(medium,1601+i,v)
   click(medium,1612);wait(p,lambda:'[DPFMS] samples=64' in read(),'GPU field active');clear=capture('ior1')
   write(medium,1602,1.6);click(medium,1612);wait(p,lambda:'ior=1.6' in read(),'Snell optical index');refracted=capture('refraction')
   write(medium,1608,4);write(medium,1609,.5);click(medium,1612);absorbed=capture('absorption')
   write(medium,1603,3);write(medium,1604,.6);click(medium,1612);scattered=capture('scattering')
   write(medium,1606,5);click(medium,1612);coupled=capture('tm_coupled')
   changes={'refraction':difference(clear,refracted),'absorption':difference(refracted,absorbed),'scattering':difference(absorbed,scattered),'curvature_coupling':difference(scattered,coupled)}
   assert all(v>.05 for v in changes.values()),(backend,changes,read()[-1800:])
   saved=workspace/'Optics.rmeproj';write(gui,1304,saved);click(gui,1300);wait(p,saved.exists,'optics project saves');assert saved.read_text(encoding='utf-8').startswith('RME_PROJECT 3\n')
   u.SendMessageW(item(medium,1600),0xF1,0,0);click(medium,1612);wait(p,lambda:'[medium] enabled=0' in read(),'raster source restored')
   alias=workspace/'Restored.rmeproj';alias.write_bytes(saved.read_bytes());write(gui,1304,alias);click(gui,1302);wait(p,lambda:'[project] opened=' in read(),'optics restored')
   assert abs(float(text(item(medium,1602)))-1.6)<1e-4 and abs(float(text(item(medium,1606)))-5)<1e-4
   assert u.SendMessageW(item(light,1500),0x18B,0,0)==2
   close(p,shell);assert p.returncode==0,read()[-3000:];assert 'validationErrors=0' in read(),read()[-3000:]
   results[backend]={'light_pixel_difference':difference(dark,lit),'optical_pixel_differences':changes,'project_restore':True,'validation_errors':0}
  finally:
   if p.poll()is None:close(p,shell)
 (OUT/'report.json').write_text(json.dumps(results,indent=2),encoding='utf-8');print(json.dumps(results,indent=2))
if __name__=='__main__':main()
