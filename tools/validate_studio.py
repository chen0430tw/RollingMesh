"""Real Studio entry, integrated menus, asset removal and saved scene deletion."""
from pathlib import Path
import ctypes as C
import ctypes.wintypes as W
import json, struct, subprocess, tempfile, time
from validate_suite import u, item, text, write, click, wait, ROOT
from validate_suite import find, pages
def controls(p):
    shell=wait(p,lambda:find(p).get('RME_EditorSuite'),'Studio window')
    children=wait(p,lambda:find(p,shell) if {'RME_Gui','RME_Common_RHI'}<=find(p,shell).keys() else None,'embedded controls')
    gui=children['RME_Gui']
    panels=wait(p,lambda:pages(gui) if len(pages(gui))==13 else None,'all editor panels')
    return shell,gui,children['RME_Common_RHI'],panels
def close(p,shell):
    if p.poll() is None:u.PostMessageW(shell,0x10,0,0);p.wait(timeout=30)

OUT=ROOT/'out/profiling/studio';OUT.mkdir(parents=True,exist_ok=True)
u.GetMenu.argtypes=[W.HWND];u.GetMenu.restype=W.HMENU
u.GetSubMenu.argtypes=[W.HMENU,C.c_int];u.GetSubMenu.restype=W.HMENU
u.GetMenuItemCount.argtypes=[W.HMENU];u.GetMenuItemCount.restype=C.c_int
u.IsWindowEnabled.argtypes=[W.HWND];u.IsWindowEnabled.restype=W.BOOL
u.IsWindowVisible.argtypes=[W.HWND];u.IsWindowVisible.restype=W.BOOL
checks=[]
def check(value,name):
    assert value,name
    checks.append({'name':name,'passed':True});print('PASS',name,flush=True)
def count(h):return u.SendMessageW(h,0x18B,0,0)
def select_asset(panel,name):
    box=item(panel,600)
    for i in range(count(box)):
        value=C.create_unicode_buffer(32768);u.SendMessageW(box,0x189,i,C.cast(value,C.c_void_p).value)
        if name in value.value:u.SendMessageW(box,0x186,i,0);return box
    raise AssertionError('missing asset '+name)
def launch(backend,workspace,tag):
    log=OUT/(backend+'_'+tag+'.log')
    with log.open('w',encoding='utf-8') as stream:
        p=subprocess.Popen([str(ROOT/'build_msvc/rme_studio.exe'),f'--backend={backend}',f'--project={workspace}','--gamepad=0','--audio-offline','--discard-on-close','--validation'],cwd=Path(tempfile.gettempdir()),stdout=stream,stderr=subprocess.STDOUT)
    return p,log
def finish(p,shell,log):
    close(p,shell);value=log.read_text(encoding='utf-8',errors='replace')
    assert p.returncode==0,value
    assert 'validationErrors=0' in value,value

exe=(ROOT/'build_msvc/rme_studio.exe').read_bytes();pe=struct.unpack_from('<I',exe,0x3c)[0]
check(struct.unpack_from('<H',exe,pe+24+68)[0]==2,'rme_studio is a Windows GUI executable without a console')
report={'complete':False,'checks':checks}
try:
 for backend in ('d3d12','vulkan'):
    workspace=Path(tempfile.mkdtemp(prefix='rme_studio_'))/'中文 工作区';workspace.mkdir()
    model=workspace/'可删除模型.obj';model.write_text('v -1 0 0\nv 1 0 0\nv 0 2 0\nf 1 2 3\n',encoding='utf-8')
    p,log=launch(backend,workspace,'edit');shell=None
    try:
        shell,gui,view,panels=controls(p);assets=panels['assets'];placed=panels['placement']
        wait(p,lambda:'[project] opened=' in log.read_text(encoding='utf-8',errors='replace'),'starter project opens')
        check((workspace/'Studio.rmeproj').is_file() and (workspace/'Scenes/Studio.rmscene').is_file() and (workspace/'Scripts').is_dir(),backend+' initializes all starter project directories without --gui')
        menu=u.GetMenu(shell)
        check(menu and u.GetMenuItemCount(menu)==6 and u.GetMenuItemCount(u.GetSubMenu(menu,2))==13,backend+" unifies file, edit, all 13 tool panels, run, language and help menus")
        for i,name in enumerate(('world','stream','network','assets','materials','motion','particles','project','plugins','placement','spectrum','lights','medium')):
            u.PostMessageW(shell,0x111,101+i,0);wait(p,lambda h=panels[name]:u.IsWindowVisible(h),'menu panel '+name)
        check(True,backend+' every native tool menu opens its existing panel')
        click(gui,104);write(assets,601,model);click(assets,603)
        wait(p,lambda:count(item(assets,600))==2 and count(item(placed,1200))==1,'import and place asset')
        u.SendMessageW(item(assets,607),0xF1,0,0);select_asset(assets,model.name);click(assets,606)
        wait(p,lambda:count(item(assets,600))==1,'catalog-only removal')
        click(assets,605);time.sleep(.1)
        check(count(item(placed,1200))==1 and count(item(assets,600))==1 and model.exists(),backend+' catalog-only deletion preserves scene and source through refresh')
        u.PostMessageW(shell,0x111,1300,0);wait(p,lambda:'[project] saved=' in log.read_text(encoding='utf-8',errors='replace'),'save edited project')
    finally:
        if shell:finish(p,shell,log)
    p,log=launch(backend,workspace,'reopen');shell=None
    try:
        shell,gui,view,panels=controls(p);assets=panels['assets'];placed=panels['placement']
        wait(p,lambda:'[project] opened=' in log.read_text(encoding='utf-8',errors='replace'),'reopen')
        check(count(item(assets,600))==1 and count(item(placed,1200))==1,backend+' deleted registration stays removed after saved project reopens')
        click(gui,104);write(assets,601,model);click(assets,603)
        wait(p,lambda:count(item(assets,600))==2 and count(item(placed,1200))==2,'reimport source')
        # Typing in an edit field must not invoke either delete action.
        u.PostMessageW(item(assets,601),0x100,0x2E,1);time.sleep(.1)
        check(count(item(assets,600))==2 and count(item(placed,1200))==2,backend+' Delete in an edit field preserves assets and objects')
        u.SendMessageW(item(assets,607),0xF1,1,0);box=select_asset(assets,model.name)
        u.PostMessageW(box,0x100,0x2E,1)
        wait(p,lambda:count(item(assets,600))==1 and count(item(placed,1200))==0,'Delete key removes registration and matching instances')
        check(model.exists(),backend+' asset Delete removes both instances while preserving original file')
        write(assets,601,model);click(assets,603);wait(p,lambda:count(item(placed,1200))==1,'import for scene delete')
        click(gui,110);click(placed,1201);u.PostMessageW(item(placed,1200),0x100,0x2E,1)
        wait(p,lambda:count(item(placed,1200))==0,'scene Delete')
        check(count(item(assets,600))==2 and model.exists(),backend+' scene Delete preserves reusable catalog and source')
        click(gui,101);click(panels['world'],1806)
        wait(p,lambda:'停止' in text(item(panels['world'],1806)),'Play starts')
        check(not u.IsWindowEnabled(item(assets,606)) and not u.IsWindowEnabled(item(placed,1225)),backend+' deleting assets and objects is disabled during Play')
        click(panels['world'],1806);wait(p,lambda:'开始' in text(item(panels['world'],1806)),'Play stops')
        check(u.IsWindowEnabled(item(assets,606)),backend+' deletion re-enables after Stop')
        select_asset(assets,model.name);click(assets,606);wait(p,lambda:count(item(assets,600))==1,'remove last registration')
        u.PostMessageW(shell,0x111,1300,0);wait(p,lambda:'[project] saved=' in log.read_text(encoding='utf-8',errors='replace'),'save deletions')
    finally:
        if shell:finish(p,shell,log)
    p,log=launch(backend,workspace,'final');shell=None
    try:
        shell,gui,view,panels=controls(p);wait(p,lambda:'[project] opened=' in log.read_text(encoding='utf-8',errors='replace'),'final reopen')
        check(count(item(panels['assets'],600))==1 and count(item(panels['placement'],1200))==0 and model.exists(),backend+' final saved deletions persist without resurrection')
    finally:
        if shell:finish(p,shell,log)
 report['complete']=True
finally:
 (OUT/'report.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
