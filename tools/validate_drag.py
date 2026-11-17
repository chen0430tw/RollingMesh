"""Physical desktop drag: marquee and continuously moving a selected mesh."""
import ctypes as C,ctypes.wintypes as W,time,tempfile,json
from pathlib import Path
from validate_spectrum import launch,controls,close
from validate_suite import u,item,write,click,wait,text,screenshot,ROOT
OUT=ROOT/'out/profiling/drag';OUT.mkdir(parents=True,exist_ok=True)
class Mouse(C.Structure):_fields_=[('dx',W.LONG),('dy',W.LONG),('data',W.DWORD),('flags',W.DWORD),('time',W.DWORD),('extra',C.c_size_t)]
class Key(C.Structure):_fields_=[('key',W.WORD),('scan',W.WORD),('flags',W.DWORD),('time',W.DWORD),('extra',C.c_size_t)]
class Payload(C.Union):_fields_=[('mouse',Mouse),('key',Key)]
class Input(C.Structure):_fields_=[('kind',W.DWORD),('payload',Payload)]
u.SendInput.argtypes=[W.UINT,C.POINTER(Input),C.c_int];u.SendInput.restype=W.UINT
u.WindowFromPoint.argtypes=[W.POINT];u.WindowFromPoint.restype=W.HWND
u.SetWindowPos.argtypes=[W.HWND,W.HWND,C.c_int,C.c_int,C.c_int,C.c_int,W.UINT]
def mouse(flags):
 e=Input();e.payload.mouse.flags=flags;assert u.SendInput(1,C.byref(e),C.sizeof(e))==1
def owned(p,xy):
 pid=W.DWORD();u.GetWindowThreadProcessId(u.WindowFromPoint(W.POINT(*xy)),C.byref(pid));return pid.value==p.pid
def main():
 results={};original=W.POINT();u.GetCursorPos(C.byref(original))
 try:
  for backend in ('vulkan','d3d12'):
   workspace=Path(tempfile.mkdtemp(prefix='rme_drag_'));scene=workspace/'scene.rmscene';obj=workspace/'Cube.obj'
   scene.write_text('floor 0\nspawn 0 5\nbox 0 -.1 0 8 .1 8 .2 .25 .3\n',encoding='utf-8');obj.write_text('v -1 0 -1\nv 1 0 -1\nv 0 2 0\nv 0 0 1\nf 1 3 2\nf 1 4 3\nf 2 3 4\nf 1 2 4\n',encoding='utf-8')
   p,log=launch(backend,workspace,scene,tag='drag')
   try:
    shell,gui,view,panels=controls(p);a=panels['assets'];q=panels['placement'];click(gui,104);write(a,601,obj);click(a,603);wait(p,lambda:u.SendMessageW(item(q,1200),0x18B,0,0)==1,'one selected mesh');click(gui,110)
    old=u.SetThreadDpiAwarenessContext(C.c_void_p(-4));u.ShowWindow(shell,9);u.SetWindowPos(shell,W.HWND(-1),0,0,1800,980,0x40);u.SetForegroundWindow(shell);time.sleep(.35)
    r=W.RECT();u.GetWindowRect(view,C.byref(r));start=(int((r.left+r.right)/2),int((r.top+r.bottom)/2));assert owned(p,start),'mouse target is outside test process'
    before=float(text(item(q,1203)));u.SetCursorPos(*start);mouse(2)
    try:
     time.sleep(.15)
     for i in range(1,13):u.SetCursorPos(start[0]+i*7,start[1]);time.sleep(.035)
     wait(p,lambda:abs(float(text(item(q,1203)))-before)>.1,'selected mesh moves before mouse release')
     moving=float(text(item(q,1203)));screenshot(shell,OUT/f'{backend}_moving.png')
    finally:mouse(4)
    time.sleep(.15)
    click(q,1201)
    for control,value in ((1203,0),(1204,0),(1205,0)):write(q,control,value)
    click(q,1208);wait(p,lambda:abs(float(text(item(q,1203))))<.001,'reset object');click(q,1202)
    u.SetCursorPos(*start);mouse(2)
    try:
     time.sleep(.15)
     for i in range(1,13):u.SetCursorPos(start[0]+i*6,start[1]);time.sleep(.035)
     wait(p,lambda:abs(float(text(item(q,1203))))>.1,'unselected mesh can be grabbed and moved directly')
    finally:mouse(4)
    # Drag from blank viewport space. Selection mode must remain usable after object translation.
    start=(r.left+12,r.top+12);end=(r.right-12,r.bottom-12);assert owned(p,start)
    u.SetCursorPos(*start);mouse(2)
    try:
     time.sleep(.1)
     for i in range(1,13):u.SetCursorPos(round(start[0]+(end[0]-start[0])*i/12),round(start[1]+(end[1]-start[1])*i/12));time.sleep(.025)
     screenshot(shell,OUT/f'{backend}_marquee.png')
    finally:mouse(4);u.SetThreadDpiAwarenessContext(old)
    wait(p,lambda:'mouse selected=1' in log.read_text(encoding='utf-8',errors='replace'),'marquee remains operational')
    close(p,shell);data=log.read_text(encoding='utf-8',errors='replace');assert p.returncode==0 and 'validationErrors=0' in data,data[-2000:]
    results[backend]={'real_sendinput':True,'marquee':True,'continuous_object_drag':True,'grab_unselected_mesh':True,'x_before':before,'x_while_mouse_down':moving,'validation_errors':0}
   finally:
    mouse(4)
    if p.poll()is None:close(p,shell)
 finally:u.SetCursorPos(original.x,original.y)
 (OUT/'report.json').write_text(json.dumps(results,indent=2),encoding='utf-8');print(json.dumps(results,indent=2))
if __name__=='__main__':main()
