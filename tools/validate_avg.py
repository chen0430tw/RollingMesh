"""AVG story, title screen and Esc menu through the real Studio on both RHI backends."""
from pathlib import Path
import ctypes as C, json, subprocess, tempfile, time
from validate_suite import u, item, text, write, click, wait, find, pages, screenshot, ROOT
OUT=ROOT/'out/profiling/avg';OUT.mkdir(parents=True,exist_ok=True)
raw=C.WinDLL('user32')
def key(h,vk):u.PostMessageW(h,0x100,vk,1);u.PostMessageW(h,0x101,vk,0xC0000001)
results={}
for backend in ('vulkan','d3d12'):
    workspace=Path(tempfile.mkdtemp(prefix='rme_avg_'))/'故事';workspace.mkdir()
    log=OUT/f'{backend}.log'
    def launch():
        with log.open('w',encoding='utf-8') as f:
            return subprocess.Popen([str(ROOT/'build_msvc/rme_studio.exe'),f'--backend={backend}',f'--project={workspace}','--gamepad=0','--audio-offline','--discard-on-close','--validation'],cwd=tempfile.gettempdir(),stdout=f,stderr=subprocess.STDOUT)
    read=lambda:log.read_text(encoding='utf-8',errors='replace')
    p=launch()
    try:
        shell=wait(p,lambda:find(p).get('RME_EditorSuite'),'studio')
        children=wait(p,lambda:find(p,shell) if {'RME_Gui','RME_Common_RHI'}<=find(p,shell).keys() else None,'children')
        gui,view=children['RME_Gui'],children['RME_Common_RHI'];panels=wait(p,lambda:pages(gui) if len(pages(gui))==13 else None,'panels');w=panels['world']
        wait(p,lambda:'[project] opened=' in read(),'project')
        click(gui,101);click(w,1813)
        wait(p,lambda:text(item(w,1811)).endswith('Story.rmeavg'),'sample story created')
        assert (workspace/'Scripts/Story.rmeavg').is_file()
        # 2D design: defaults, a changed title, preview, apply.
        click(w,1838);time.sleep(.2);write(w,1824,'测试游戏');time.sleep(.1)
        u.SendMessageW(item(w,1823),0xF1,1,0);click(w,1823);time.sleep(1.0);screenshot(shell,OUT/f'{backend}_design.png')
        click(w,1837);wait(p,lambda:'菜单设计已应用' in text(item(shell,2201)),'menu applied')
        u.SendMessageW(item(w,1823),0xF1,0,0);click(w,1823)
        click(w,1815);wait(p,lambda:'[menu] title' in read(),'title screen first');time.sleep(.6);screenshot(view,OUT/f'{backend}_title.png')
        key(view,0x0D);wait(p,lambda:'[avg] started=' in read() and '[avg] line' in read(),'start begins the story');time.sleep(1.2)
        screenshot(view,OUT/f'{backend}_story.png')
        for _ in range(12):
            if '[avg] choice options=2' in read():break
            key(view,0x0D);time.sleep(.25)
        wait(p,lambda:'[avg] choice options=2' in read(),'dialogue reaches the choice')
        time.sleep(.3);screenshot(view,OUT/f'{backend}_choice.png');key(view,0x31)
        wait(p,lambda:'▶ 看看场景' in read(),'choice by number key')
        # Esc menu needs real keyboard input in the foreground.
        raw.SetWindowPos(C.c_void_p(shell),C.c_void_p(-1),0,0,0,0,3);raw.SetForegroundWindow(C.c_void_p(shell));raw.SetFocus(C.c_void_p(view));time.sleep(.3)
        raw.keybd_event(0x1B,0,0,0);time.sleep(.1);raw.keybd_event(0x1B,0,2,0)
        wait(p,lambda:'[menu] pause=1' in read(),'Esc opens the designed menu');time.sleep(.5);screenshot(view,OUT/f'{backend}_pause.png')
        key(view,0x0D);wait(p,lambda:'[menu] action=resume' in read(),'resume')
        click(w,1806);wait(p,lambda:'[studio-play] stopped' in read(),'stop')
        u.PostMessageW(shell,0x111,1300,0);wait(p,lambda:'[project] saved=' in read(),'save')
        saved=(workspace/'Studio.rmeproj').read_text(encoding='utf-8')
        assert 'RME_PROJECT 5' in saved and 'Story.rmeavg' in saved and '测试游戏' in saved,'story and menus saved'
        u.PostMessageW(shell,0x10,0,0);assert p.wait(25)==0
        assert 'validationErrors=0' in read()
        p=launch();shell=wait(p,lambda:find(p).get('RME_EditorSuite'),'reopen');children=wait(p,lambda:find(p,shell) if 'RME_Gui' in find(p,shell) else None,'children')
        panels=wait(p,lambda:pages(children['RME_Gui']) if len(pages(children['RME_Gui']))==13 else None,'panels');w=panels['world']
        wait(p,lambda:text(item(w,1824))=='测试游戏' and text(item(w,1811)).endswith('Story.rmeavg'),'reopened project keeps story and menus')
        u.PostMessageW(shell,0x10,0,0);assert p.wait(25)==0
        results[backend]=dict(story=True,title=True,choice=True,pause=True,saved=True,validation_errors=0)
        print(backend,'AVG / menus: PASS',flush=True)
    finally:
        if p.poll() is None:p.terminate()
(OUT/'report.json').write_text(json.dumps(results,indent=2)+'\n',encoding='utf-8');print(json.dumps(results))
