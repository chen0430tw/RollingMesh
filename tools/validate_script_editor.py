# Exercise the actual in-engine Win32 C# editor; touch only test PIDs.
import ctypes as C,ctypes.wintypes as W,subprocess,time,json
from pathlib import Path
from PIL import ImageGrab
ROOT=Path(__file__).resolve().parents[1];OUT=ROOT/'out/profiling/script_editor';OUT.mkdir(parents=True,exist_ok=True)
u=C.windll.user32;u.SetProcessDPIAware()
u.PostMessageW.argtypes=[W.HWND,W.UINT,W.WPARAM,W.LPARAM]
u.SendMessageW.argtypes=[W.HWND,W.UINT,W.WPARAM,W.LPARAM];u.SendMessageW.restype=W.LPARAM
u.GetDlgItem.argtypes=[W.HWND,C.c_int];u.GetDlgItem.restype=W.HWND
u.SetWindowTextW.argtypes=[W.HWND,W.LPCWSTR];u.IsWindowVisible.argtypes=[W.HWND]
u.SetWindowPos.argtypes=[W.HWND,W.HWND,C.c_int,C.c_int,C.c_int,C.c_int,W.UINT]
u.GetWindowRect.argtypes=[W.HWND,C.POINTER(W.RECT)]
callback=C.WINFUNCTYPE(W.BOOL,W.HWND,W.LPARAM)
def get(h):
 n=u.SendMessageW(h,0x000e,0,0);b=C.create_unicode_buffer(n+1);u.SendMessageW(h,0x000d,n+1,C.cast(b,C.c_void_p).value);return b.value
def settext(h,value):
 value=value.replace("\r\n","\n").replace("\n","\r\n")
 b=C.create_unicode_buffer(value)
 if not u.SendMessageW(h,0x000c,0,C.cast(b,C.c_void_p).value):raise RuntimeError("WM_SETTEXT failed")
def wait(p,condition,label,timeout=25):
 end=time.monotonic()+timeout
 while time.monotonic()<end:
  if p.poll() is not None:raise RuntimeError(label+': viewer exited '+str(p.returncode))
  if condition():return
  time.sleep(.05)
 raise RuntimeError(label+': timed out')
def source(marker):return '''using System;
using Rme;
// 中文脚本：引擎内编辑、保存和热替换
namespace Rme {
 public static class RigScript {
  static bool first = true;
  public static void Update(float time, float dt) {
   if (first) { Native.Log("'''+marker+'''"); first = false; }
   int head = Native.FindBone("頭");
   if (head >= 0) Native.RotateZ(head, (float)Math.Sin(time*2)*18);
   if (Native.MorphCount() > 0) Native.SetMorph(0, 0.75f);
  }
 }
}
'''
report=[]
for viewer in ('mmd_viewer','rhi_viewer'):
 for backend in ('vulkan','d3d12'):
  name=viewer+'_'+backend;path=OUT/(name+'_中文.cs');path.write_text(source('UI-first'),encoding='utf-8')
  logpath=OUT/(name+'.log');found={}
  with logpath.open('w',encoding='utf-8') as log:
   p=subprocess.Popen([str(ROOT/'build_msvc'/(viewer+'.exe')),'--backend='+backend,'--script-editor','--validation','--script-source='+str(path)],cwd=ROOT,stdout=log,stderr=subprocess.STDOUT,creationflags=0x08000000)
   @callback
   def enum(h,l):
    pid=W.DWORD();u.GetWindowThreadProcessId(h,C.byref(pid));cls=C.create_unicode_buffer(64);u.GetClassNameW(h,cls,64)
    if pid.value==p.pid:found[cls.value]=h
    return True
   main=None
   try:
    wait(p,lambda:(u.EnumWindows(enum,0) or True) and 'RME_MonoEditor' in found,'editor startup')
    main=found['RME_MMD' if viewer=='mmd_viewer' else 'RME_Common_RHI'];editor=found['RME_MonoEditor']
    # The top-level window is visible to EnumWindows before its last child exists.
    wait(p,lambda:all(u.GetDlgItem(editor,i) for i in (101,108,109,111)),'editor controls created')
    code=u.GetDlgItem(editor,101);diag=u.GetDlgItem(editor,108);state=u.GetDlgItem(editor,109);info=u.GetDlgItem(editor,111)
    wait(p,lambda:'中文脚本' in get(code) and '骨骼' in get(info),'Unicode source and metadata initialized')
    u.PostMessageW(editor,0x0111,102,0)
    wait(p,lambda:'UI-first' in get(diag),'compile and run from editor')
    settext(code,'this is broken C# 中文');u.PostMessageW(editor,0x0111,102,0)
    wait(p,lambda:'编译失败' in get(state),'compiler failure displayed')
    if 'error CS' not in get(diag):raise RuntimeError('Compiler line diagnostics missing')
    settext(code,'using System; namespace Rme { public static class RigScript {public static void Update(float t,float dt){throw new Exception("UI-managed-failure");}}}')
    u.PostMessageW(editor,0x0111,102,0);wait(p,lambda:'UI-managed-failure' in get(diag),'runtime exception displayed')
    settext(code,source('UI-reloaded'));u.PostMessageW(editor,0x0111,102,0)
    wait(p,lambda:'UI-reloaded' in get(diag),'recover with new source without restarting')
    u.PostMessageW(editor,0x0111,103,0);wait(p,lambda:'已暂停' in get(state),'pause button')
    u.PostMessageW(editor,0x0111,103,0);wait(p,lambda:get(state)=='运行中','resume button')
    # Letters typed into the code editor must not trigger the MMD viewport hotkeys.
    for key in ('M','P','I','O',' '):
     u.PostMessageW(code,0x0100,ord(key),0);u.PostMessageW(code,0x0101,ord(key),0);time.sleep(.08)
    settext(code,source('UI-reloaded'))
    u.PostMessageW(editor,0x0111,106,0)
    wait(p,lambda:'UI-reloaded' in path.read_text(encoding='utf-8'),'save UTF-8 source')
    saved=path.read_text(encoding='utf-8')
    if saved.strip()!=source('UI-reloaded').strip():raise RuntimeError('Saved source differs from editor buffer')
    # Capture the actual application-owned editor panel as visual evidence.
    u.SetWindowPos(editor,None,25,25,1040,760,0x0040);time.sleep(.3)
    rect=W.RECT();u.GetWindowRect(editor,C.byref(rect));ImageGrab.grab(bbox=(rect.left,rect.top,rect.right,rect.bottom)).save(OUT/(name+'.png'))
    u.PostMessageW(editor,0x0111,104,0);wait(p,lambda:get(state)=='已停止','stop button')
    u.PostMessageW(editor,0x0010,0,0);wait(p,lambda:not u.IsWindowVisible(editor),'close editor keeps engine running')
    u.PostMessageW(main,0x0100,0x75,0);wait(p,lambda:u.IsWindowVisible(editor),'F6 reopens editor')
    u.PostMessageW(main,0x0010,0,0);p.wait(timeout=25)
   finally:
    if p.poll() is None:
     if main:u.PostMessageW(main,0x0010,0,0)
     try:p.wait(timeout=10)
     except subprocess.TimeoutExpired:p.terminate();p.wait(timeout=5)
  text=logpath.read_text(encoding='utf-8',errors='replace')
  if p.returncode or 'validationErrors=0' not in text:raise RuntimeError(name+' failed\n'+text[-3000:])
  if viewer=='mmd_viewer' and any(term in text for term in ('[MMD] morph=','[MMD] physics=','[MMD] ik=','[MMD] outlines=','[MMD] paused=')):raise RuntimeError('Editor input leaked into scene hotkeys')
  report.append({'viewer':viewer,'backend':backend,'unicode_save':True,'compile_and_reload':True,'errors_recoverable':True,'focus_isolated':True,'validationErrors':0})
  print(name,'native editor compile/reload/save/pause/stop/F6: PASS',flush=True)
(OUT/'verification.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
