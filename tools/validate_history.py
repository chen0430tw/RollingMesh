"""Undo/redo and click selection through the real Studio on both RHI backends."""
from pathlib import Path
import ctypes as C
import ctypes.wintypes
import json, subprocess, tempfile, time
from validate_suite import extent
from validate_suite import u, item, text, write, click, wait, find, pages, message, project, place_fields, screenshot, ROOT

OUT=ROOT/'out/profiling/history';OUT.mkdir(parents=True,exist_ok=True)
UNDO,REDO=2214,2215
def names(h):
    out=[]
    for i in range(count(h)):
        b=C.create_unicode_buffer(512);u.SendMessageW(h,0x189,i,C.cast(b,C.c_void_p).value);out.append(b.value)
    return out
def count(h):return u.SendMessageW(h,0x18B,0,0)
results={}
for backend in ('vulkan','d3d12'):
    workspace=Path(tempfile.mkdtemp(prefix='rme_history_'))/'中文';workspace.mkdir()
    model=workspace/'方锥.obj';model.write_text('v -1 0 -1\nv 1 0 -1\nv 0 2 0\nv 0 0 1\nf 1 3 2\nf 1 4 3\nf 2 3 4\nf 1 2 4\n',encoding='utf-8')
    log=OUT/f'{backend}.log'
    with log.open('w',encoding='utf-8') as f:
        p=subprocess.Popen([str(ROOT/'build_msvc/rme_studio.exe'),f'--backend={backend}',f'--project={workspace}','--gamepad=0','--audio-offline','--discard-on-close','--validation'],cwd=tempfile.gettempdir(),stdout=f,stderr=subprocess.STDOUT)
    read=lambda:log.read_text(encoding='utf-8',errors='replace')
    try:
        shell=wait(p,lambda:find(p).get('RME_EditorSuite'),'studio')
        children=wait(p,lambda:find(p,shell) if {'RME_Gui','RME_Common_RHI'}<=find(p,shell).keys() else None,'children')
        gui,view=children['RME_Gui'],children['RME_Common_RHI'];panels=wait(p,lambda:pages(gui) if len(pages(gui))==13 else None,'panels')
        a,q,lights,sp=panels['assets'],panels['placement'],panels['lights'],panels['spectrum']
        wait(p,lambda:'[project] opened=' in read(),'starter project')
        steps=[0]
        def step(redo=False):
            kind='redo=' if redo else 'undo=';before=read().count('[edit-history] '+kind)
            u.PostMessageW(shell,0x111,REDO if redo else UNDO,0)
            wait(p,lambda:read().count('[edit-history] '+kind)>before,kind+' step');time.sleep(.15);steps[0]+=1
        assert not u.IsWindowEnabled(item(shell,UNDO)) and not u.IsWindowEnabled(item(shell,REDO)),'nothing to undo in a fresh project'
        # Import -> move -> light -> spectrum -> delete, then walk back and forth.
        write(a,601,model);click(a,603);wait(p,lambda:count(item(shell,2203))==1,'hierarchy lists import')
        place_fields(q,3,0,1);click(q,1208);wait(p,lambda:'position=3,0,1' in read(),'move')
        click(lights,1501);wait(p,lambda:count(item(shell,2205))==2,'light added')
        for value in (200,300,400):
            bar=item(sp,1700);u.SendMessageW(bar,0x405,1,value);u.SendMessageW(sp,0x114,5,bar);time.sleep(.05)
        wait(p,lambda:'blend=0.4' in read(),'spectrum slider')
        click(q,1225);wait(p,lambda:count(item(shell,2203))==0,'delete object')
        step();assert count(item(shell,2203))==1,'undo restores the deleted object'
        assert float(text(item(q,1203)))==3,'restored object keeps its transform'
        step();assert text(item(sp,1402))=='1','a whole slider drag is one undo step'
        step();assert count(item(shell,2205))==1,'undo removes the light'
        step();assert float(text(item(q,1203)))==0,'undo restores the position'
        step();assert count(item(shell,2203))==0,'undo removes the import';assert model.exists()
        assert not u.IsWindowEnabled(item(shell,UNDO)) and u.IsWindowEnabled(item(shell,REDO)),'history ends disable buttons'
        for _ in range(4):step(True)
        assert count(item(shell,2203))==1 and float(text(item(q,1203)))==3 and count(item(shell,2205))==2 and text(item(sp,1402))=='0.4','redo replays every section'
        # Redo history is dropped by a new edit.
        click(lights,1501);wait(p,lambda:count(item(shell,2205))==3,'new edit');time.sleep(.1)
        assert not u.IsWindowEnabled(item(shell,REDO)),'new edit clears redo'
        step()
        # A failed edit records nothing.
        place_fields(q,0,0,0,0,-1);click(q,1208);time.sleep(.3);step();assert text(item(sp,1402))=='1' and count(item(shell,2205))==2,'failed edit was not recorded'
        step(True);step(True);assert count(item(shell,2205))==3
        # Removing an asset restores both instances and registration.
        wait(p,lambda:count(item(shell,2203))>=1,'instance before asset removal')
        assets=item(a,600);total=count(assets)
        for i in range(total):
            b=C.create_unicode_buffer(512);u.SendMessageW(assets,0x189,i,C.cast(b,C.c_void_p).value)
            if '方锥' in b.value:u.SendMessageW(assets,0x186,i,0)
        click(a,606);wait(p,lambda:count(assets)==total-1 and count(item(shell,2203))==0,'asset removed')
        step();assert count(assets)==total and count(item(shell,2203))==1,'undo restores asset registration and instance'
        # Clicking in the dock chooses the asset for both views.
        dock=item(shell,2211);row=None
        for i in range(count(dock)):
            b=C.create_unicode_buffer(512);u.SendMessageW(dock,0x189,i,C.cast(b,C.c_void_p).value)
            if '方锥' in b.value:row=i
        u.SendMessageW(dock,0x186,row,0);u.PostMessageW(shell,0x111,(1<<16)|2211,dock)
        wait(p,lambda:'方锥' in text(item(shell,2201)),'dock click selects the asset')
        chosen=u.SendMessageW(assets,0x188,0,0);b=C.create_unicode_buffer(512);u.SendMessageW(assets,0x189,chosen,C.cast(b,C.c_void_p).value);assert '方锥' in b.value
        u.PostMessageW(shell,0x111,604,item(shell,604));wait(p,lambda:count(item(shell,2203))==2,'clicked asset enters the scene')
        # Hierarchy click selects the object in the scene.
        h=item(shell,2203);u.SendMessageW(h,0x185,0,-1);u.SendMessageW(h,0x185,1,0);u.PostMessageW(shell,0x111,(1<<16)|2203,h)
        wait(p,lambda:'所选 1 /' in text(item(q,1224)),'hierarchy click selects')
        # Every built-in primitive is added beside existing objects and undoes.
        for i,name in enumerate(('Cube','Pyramid','Cone','Cylinder','Sphere','Plane')):
            u.PostMessageW(shell,0x111,2220+i,0);wait(p,lambda:'[editor-primitive] '+name in read(),'add '+name)
        wait(p,lambda:count(item(shell,2203))==8,'six primitives');time.sleep(.3)
        xs=[l.split('at=')[1] for l in read().splitlines() if l.startswith('[editor-primitive]')]
        assert len(set(xs))==6,'primitives do not overlap'
        assert (workspace/'Assets/Primitives/Pyramid.obj').is_file()
        step();assert count(item(shell,2203))==7;step(True);assert count(item(shell,2203))==8
        screenshot(shell,OUT/f'{backend}.png')
        # Pictures: chosen -> thumbnail; placed -> texture on the selection, or a board.
        from PIL import Image
        picture=workspace/'图片.png';art=Image.new('RGB',(200,100),(30,160,60));art.paste((220,40,40),(0,0,100,50));art.paste((40,60,220),(100,50,200,100));art.save(picture)
        write(a,601,picture);click(a,603);wait(p,lambda:any('图片.png' in n for n in names(assets)),'register picture');time.sleep(.2)
        u.SendMessageW(assets,0x186,next(i for i,n in enumerate(names(assets)) if '图片.png' in n),0);u.PostMessageW(a,0x111,(1<<16)|600,assets)
        wait(p,lambda:u.IsWindowVisible(item(shell,2230)) and text(item(shell,2231))=='200 × 100','thumbnail')
        click(q,1202);time.sleep(.2);n=count(item(shell,2203));click(a,604);wait(p,lambda:'[editor-image] board 200x100' in read(),'picture board');wait(p,lambda:count(item(shell,2203))==n+1,'board object')
        u.PostMessageW(shell,0x111,2221,0);wait(p,lambda:read().count('[editor-primitive] Pyramid')==2,'pyramid');time.sleep(.2)
        u.SendMessageW(assets,0x186,next(i for i,n in enumerate(names(assets)) if '图片.png' in n),0);click(a,604);wait(p,lambda:'[editor-image] applied 200x100 targets=1' in read(),'picture applied')
        assert 'vt ' in (workspace/'Assets/Primitives/Pyramid.obj').read_text()
        step();step(True)
        # Drag out of the asset dock: picture onto a model, picture and model onto the ground.
        w,h=extent(view);dock=item(shell,2211)
        def drag(name,x,y,cancel=False):
            i=next(i for i,n in enumerate(names(dock)) if name in n);r=C.wintypes.RECT();u.SendMessageW(dock,0x198,i,C.cast(C.byref(r),C.c_void_p).value)
            a0=C.wintypes.POINT(r.left+8,(r.top+r.bottom)//2);b0=C.wintypes.POINT(x,y);u.ClientToScreen(view,C.byref(b0));u.ClientToScreen(dock,C.byref(a0))
            # Real mouse input: capture only behaves like a drag with a physical button.
            raw=C.WinDLL('user32');raw.SetWindowPos(C.c_void_p(shell),C.c_void_p(-1),0,0,0,0,3);raw.SetForegroundWindow(C.c_void_p(shell))
            raw.SetCursorPos(a0.x,a0.y);time.sleep(.1);raw.mouse_event(2,0,0,0,0);time.sleep(.05)
            try:
                for k in range(1,9):raw.SetCursorPos(a0.x+(b0.x-a0.x)*k//8,a0.y+(b0.y-a0.y)*k//8);time.sleep(.03)
                time.sleep(.2);seen=text(item(shell,2201))
                if cancel:raw.keybd_event(0x1B,0,0,0);raw.keybd_event(0x1B,0,2,0);time.sleep(.2)
            finally:raw.mouse_event(4,0,0,0,0)
            time.sleep(.2);return seen
        n=count(item(shell,2203));before=read().count('[editor-drop]')
        assert '在此放置' in drag('Cone.obj',w//2,int(h*.85));wait(p,lambda:read().count('[editor-drop] kind=3')==1 and count(item(shell,2203))==n+1,'model dropped')
        at=[l for l in read().splitlines() if l.startswith('[editor-drop] kind=3')][0].split('at=')[1].split(',')
        assert abs(float(text(item(q,1203)))-float(at[0]))<.01 and abs(float(text(item(q,1205)))-float(at[1]))<.01,'dropped where released'
        assert '应用到「' in drag('图片.png',w//2,int(h*.85)-6);wait(p,lambda:'[editor-drop] kind=1 object=' in read(),'picture dropped on model')
        assert count(item(shell,2203))==n+1 and '[editor-image] applied' in read()
        assert '图片板' in drag('图片.png',int(w*.08),int(h*.95));wait(p,lambda:count(item(shell,2203))==n+2,'picture dropped on the ground')
        drag('Cone.obj',w//2,int(h*.9),cancel=True);time.sleep(.3);assert count(item(shell,2203))==n+2,'Esc cancels'
        step();step();step();assert count(item(shell,2203))==n,'drops undo one by one'
        step(True);step(True);step(True);assert count(item(shell,2203))==n+2
        # A GIMI .buf is registered and loaded as the mod .ini that references it.
        blend=ROOT/'vulkan/assets/Citlali/CitlaliBlend.buf'
        if blend.is_file():
            write(a,601,blend);click(a,603);wait(p,lambda:any('Citlali.ini' in x for x in names(assets)),'buf resolves to its ini')
            assert not any('.buf' in x for x in names(assets)),'raw buffers are not registered'
            step();time.sleep(.2)
        # Replace the playable figure from the asset list, undo it, play with it and save it.
        world=panels['world'];original=text(item(world,1800));candidates=[model]
        gene=ROOT/'vulkan/assets/MMD/Gene/Gene_light.pmx';fox=ROOT/'vulkan/assets/Fox.glb'
        candidates+=[c for c in (fox,gene) if c.is_file()]
        for c in candidates[1:]:
            write(a,601,c);click(a,603);wait(p,lambda:any(c.name in n for n in names(assets)),'register '+c.name);time.sleep(.3)
        for c in candidates:
            i=next(i for i,n in enumerate(names(assets)) if c.name in n);u.SendMessageW(assets,0x186,i,0);click(a,2217)
            wait(p,lambda:c.name in text(item(world,1800)),'replace figure with '+c.name);time.sleep(.2)
            click(world,1806);wait(p,lambda:'停止' in text(item(world,1806)),'play as '+c.name);time.sleep(.5)
            click(world,1806);wait(p,lambda:'开始' in text(item(world,1806)),'stop');time.sleep(.2)
        last=text(item(world,1800));step();assert text(item(world,1800))!=last,'undo restores the previous figure'
        step(True);assert text(item(world,1800))==last
        click(world,2218);wait(p,lambda:text(item(world,1800))==original,'default figure');step();assert text(item(world,1800))==last
        u.PostMessageW(shell,0x111,1300,0);wait(p,lambda:'[project] saved=' in read(),'save');time.sleep(.2)
        assert Path(last).name in (workspace/'Studio.rmeproj').read_text(encoding='utf-8')
        u.PostMessageW(shell,0x10,0,0);assert p.wait(25)==0
        again=subprocess.run([str(ROOT/'build_msvc/rhi_viewer.exe'),f'--backend={backend}',str(workspace/'Studio.rmeproj'),'--frames=8','--hidden','--gamepad=0','--audio-offline','--discard-on-close','--validation'],capture_output=True,timeout=60)
        out=again.stdout.decode('utf-8','replace');assert again.returncode==0 and 'validationErrors=0' in out,out[-1500:]
        data=read();assert 'validationErrors=0' in data,data[-3000:]
        results[backend]=dict(steps=steps[0],validation_errors=0)
    finally:
        if p.poll() is None:p.terminate()
(OUT/'report.json').write_text(json.dumps(results,indent=2)+'\n',encoding='utf-8');print(json.dumps(results))
