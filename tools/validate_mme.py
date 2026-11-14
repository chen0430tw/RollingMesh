"""MME numeric tests are in CTest; these validate real models, effects and API parity."""
import json,os,subprocess
from pathlib import Path
from PIL import Image,ImageChops,ImageStat
ROOT=Path(__file__).resolve().parents[1];OUT=ROOT/'out/profiling/mme';OUT.mkdir(parents=True,exist_ok=True)
PACK=ROOT/'build_msvc/mme';env=os.environ.copy();env['VK_VALIDATION_VALIDATE_SYNC']='true'
fx=lambda name:'--mme='+str(PACK/name/'effect.rmefx')
base=['--hidden','--validation','--frames=120']
cases={
 'baseline':[],
 'fxaa':[fx('fxaa')],
 'cinematic':[fx('cinematic')],
 'object':['--material-fx'],
 'chain':['--material-fx',fx('cinematic'),fx('fxaa')],
 'post_identity':[fx('cinematic'),'--mme-param=BloomStrength:0','--mme-param=Exposure:1','--mme-param=Saturation:1','--mme-param=Vignette:0'],
 'material_parameter':['--material-fx','--material-param=RimStrength:0'],
 'pulse_1':[fx('pulse'),'--vmd=none','--physics=0','--frames=60'],
 'pulse_2':[fx('pulse'),'--vmd=none','--physics=0','--frames=120'],
 'direct_fx':['--mme='+str(ROOT/'third_party/mme_fxaa/FXAA.fx')],
}
images={};report={}
for case,args in cases.items():
 for backend in ('vulkan','d3d12'):
  name=case+'_'+backend;capture=OUT/(name+'.ppm')
  command=[str(ROOT/'build_msvc/mmd_viewer.exe'),'--backend='+backend,*base,*args,'--capture='+str(capture)]
  result=subprocess.run(command,cwd=ROOT,env=env,text=True,encoding='utf-8',errors='replace',stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=90,creationflags=0x08000000)
  (OUT/(name+'.log')).write_text(result.stdout,encoding='utf-8')
  if result.returncode or 'validationErrors=0' not in result.stdout:raise RuntimeError(name+' failed:\n'+result.stdout[-6000:])
  image=Image.open(capture).convert('RGB');image.save(OUT/(name+'.png'));images[case,backend]=image
  if len(image.getcolors(image.width*image.height))<100:raise RuntimeError(name+' appears blank')
 mae=ImageStat.Stat(ImageChops.difference(images[case,'vulkan'],images[case,'d3d12'])).mean
 if max(mae)>.2:raise RuntimeError(case+' API mismatch: '+str(mae))
 report[case]={'backend_mae':mae}
 if case not in ('baseline','pulse_1','pulse_2'):
  effect=ImageStat.Stat(ImageChops.difference(images[case,'vulkan'],images['baseline','vulkan'])).mean
  if case=='post_identity':
   if max(effect)>.02:raise RuntimeError('Identity parameter overrides did not restore the original image: '+str(effect))
  elif max(effect)==0:raise RuntimeError(case+' did not affect image')
  report[case]['effect_mae']=effect
 print(case,'PASS',report[case],flush=True)
for a,b in (('pulse_1','pulse_2'),('object','material_parameter')):
 delta=ImageStat.Stat(ImageChops.difference(images[a,'vulkan'],images[b,'vulkan'])).mean
 if max(delta)==0:raise RuntimeError(a+'/'+b+' produced no change')
 report[a]['comparison_'+b]=delta
if images['direct_fx','vulkan'].tobytes()!=images['fxaa','vulkan'].tobytes():raise RuntimeError('Direct FX compilation differs from cooked FXAA')
(OUT/'verification.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
print('All MME image/effect checks passed.')
