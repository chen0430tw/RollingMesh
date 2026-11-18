"""Real two-backend checks using only the generated character and sample scene."""
import argparse,json,re,subprocess,sys
from pathlib import Path
from PIL import Image,ImageChops,ImageStat

def validate(root,build,output):
    output.mkdir(parents=True,exist_ok=True)
    exe=build/'rhi_viewer.exe';scene=build/'sample_content/scenes/mini.rmscene';character=build/'sample_content/assets/robot.glb'
    report={'checks':[],'runs':{}}
    def check(value,name):
        report['checks'].append({'name':name,'passed':bool(value)})
        if not value:raise RuntimeError(name)
        print('PASS',name,flush=True)
    def run(name,backend,arguments=(),frames=6,scene_path=scene,play=True):
        capture=output/(name+'.ppm');command=[str(exe),'--backend='+backend,'--hidden','--validation','--frames='+str(frames),'--scene='+str(scene_path),'--capture='+str(capture)]
        if play:command+=['--play','--character='+str(character)]
        mask=output/(name+'.mask.ppm')
        if '--no-ao'not in arguments:command+=['--capture-mask='+str(mask)]
        result=subprocess.run(command+list(arguments),stdout=subprocess.PIPE,stderr=subprocess.PIPE,timeout=90,cwd=root)
        (output/(name+'.out')).write_bytes(result.stdout);(output/(name+'.err')).write_bytes(result.stderr)
        text=result.stdout.decode('utf-8','replace');report['runs'][name]={'exit':result.returncode,'capture':str(capture)}
        check(result.returncode==0 and 'validationErrors=0' in text,name+' exits cleanly with no GPU validation errors')
        image=Image.open(capture).convert('RGB');check(image.width>0 and image.height>0,name+' produces a valid capture')
        if '--no-ao'not in arguments:
            matte=Image.open(mask).convert('RGB');allowed=(1,2,3,6)
            lookup=[255 if value in allowed else 0 for value in range(256)]
            channels=[channel.point(lookup) for channel in matte.split()]
            valid=ImageChops.lighter(ImageChops.lighter(channels[0],channels[1]),channels[2])
            check(valid.getextrema()==(255,255),name+' every mask pixel has an RGB channel in {1,2,3,6}')
            matte.save(output/(name+'.mask.png'))
        return image,text
    def position(text):
        match=re.search(r'\[play\] position=([-+\d.eE]+),([-+\d.eE]+),([-+\d.eE]+) state=(-?\d+)',text)
        if not match:raise RuntimeError('missing play result')
        return [float(match[i])for i in (1,2,3)],int(match[4])
    try:
        for backend in ('d3d12','vulkan'):
            off=['--no-lod','--no-ao','--no-shadows']
            cpu,_=run(backend+'_cpu',backend,off+['--cpu-draw'])
            gpu,_=run(backend+'_gpu',backend,off)
            check(ImageChops.difference(cpu,gpu).getbbox()is None,backend+' indirect reference matches direct draw pixel for pixel')
            near,text=run(backend+'_near',backend,frames=8)
            near.save(output/(backend+'_near.png'))
            _,far=run(backend+'_far',backend,['--preview-distance=120'],frames=8)
            lod=re.search(r'\[skin-lod\] base_triangles=(\d+) triangles=(\d+) levels=(\d+)',far)
            check(lod and int(lod[3])>=2 and int(lod[2])<int(lod[1]),backend+' animated character actually switches to reduced LOD')
            save=output/(backend+'.rmegame')
            _,moving=run(backend+'_moving',backend,['--play-input=0,1','--save-game='+str(save)],frames=120)
            p,state=position(moving);check(abs(p[2]-1)<.12 and state==1,backend+' fixed movement selects walking animation')
            _,loaded=run(backend+'_loaded',backend,['--load-game='+str(save),'--play-input=0,0'],frames=1)
            q,_=position(loaded);check(abs(p[0]-q[0])<1e-4 and abs(p[2]-q[2])<1e-4,backend+' restart restores saved player position')
            _,wall=run(backend+'_wall',backend,['--play-input=0,1'],frames=240)
            p,state=position(wall);check(1.2<p[2]<1.8 and state==0,backend+' collision stops movement and returns animation to idle')
            flat=output/'flat.rmscene';flat.write_text('floor 0\nspawn 0 0\nbox 0 -0.25 0 100 .25 100 .5 .5 .5\n',encoding='utf-8')
            plain,_=run(backend+'_flat_off',backend,['--no-ao','--no-shadows'],scene_path=flat,play=False)
            ao,_=run(backend+'_flat_on',backend,['--no-shadows'],scene_path=flat,play=False)
            difference=ImageStat.Stat(ImageChops.difference(plain,ao));report['runs'][backend+'_flat_on']['mean_difference']=difference.mean
            check(max(difference.mean)<.15,backend+' flat plane has no significant false SSAO')
        a=Image.open(output/'d3d12_near.ppm');b=Image.open(output/'vulkan_near.ppm');difference=ImageStat.Stat(ImageChops.difference(a,b));report['backend_mean_difference']=difference.mean
        check(max(difference.mean)<.5,'two-backend final images agree within rasterization tolerance')
        report['complete']=True
    except Exception as error:
        report.update(complete=False,error=str(error));raise
    finally:
        (output/'report.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('--build',type=Path);parser.add_argument('--output',type=Path);args=parser.parse_args();root=Path(__file__).resolve().parents[1]
    try:validate(root,(args.build or root/'build_msvc').resolve(),(args.output or root/'out/profiling/shared_runtime').resolve())
    except Exception as error:print('FAIL',error,file=sys.stderr);sys.exit(1)
