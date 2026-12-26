# Live2D step 5: what VTube Studio wants: a 256 px portrait for its model list, and its settings file.
import hashlib,canon
from check_l2d import *
from scipy.ndimage import gaussian_filter
m=Moc(R/f'{NAME}.moc3');t,b=[(1.93-canon.real_z(v))*2000 for v in(1.865,1.315)];side=round(b-t);BOX=(round(1500-side/2),round(t),round(1500-side/2)+side,round(t)+side);N=1024 # exactly square; drawn at 4x, then reduced
i=np.asarray(raster(m,load(1),BOX,N/(BOX[2]-BOX[0]),dict(AngleX=-6,AngleZ=6,EyeLOpen=1,EyeROpen=1,MouthForm=1,MouthOpenY=.45,HairAhoge=.3)).convert('RGB')).astype(float)/255
flat=np.array([.74,.79,.86]);a=np.clip(gaussian_filter((abs(i-flat).max(-1)>.02).astype(float),.8),0,1)[...,None] # raster() draws on this one flat colour
y,x=np.mgrid[:N,:N]/N;r=np.hypot(x-.5,y-.45)[...,None];bg=np.array([1,.97,.90])*(1-np.clip(r*1.35,0,1))+np.array([.55,.74,.93])*np.clip(r*1.35,0,1)
halo=np.clip(gaussian_filter(a[...,0],9)*2.2,0,1)[...,None];bg=bg*(1-halo)+halo # white edge, so the hair stands out when small
Image.fromarray(((bg*(1-a)+i*a).clip(0,1)*255).round().astype('u1')).resize((256,256),Image.LANCZOS).save(R/'icon.jpg',quality=94,subsampling=0)
V=R/f'{NAME}.vtube.json';v=json.load(open(S.parent/'templates/vtube.json',encoding='utf8'));known=set(m.d['param.id']);v['Name']=NAME;v['FileReferences']['Model']=f'{NAME}.model3.json'
if not canon.ALICE:v['ModelID']=hashlib.md5(f'RollingMesh {NAME}'.encode()).hexdigest();v['ParameterSettings']=[p for p in v['ParameterSettings'] if p['OutputLive2D'] in known]
json.dump(v,open(V,'w',encoding='utf8',newline='\n'),ensure_ascii=False,indent=1);f=v['FileReferences'];have={p.name for p in R.rglob('*.json')}|{p.name for p in R.glob('*.jpg')};ids=set(m.d['param.id'])
want=[f[k] for k in('Icon','Model','IdleAnimation','IdleAnimationWhenTrackingLost')]+[h['File'] for h in v['Hotkeys']]
print('CHECK vtube files missing',[w for w in want if w not in have],'unknown parameters',[p['OutputLive2D'] for p in v['ParameterSettings'] if p['OutputLive2D'] not in ids],'inputs',len(v['ParameterSettings']),'buttons',len(v['Hotkeys']))
