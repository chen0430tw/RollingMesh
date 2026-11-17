"""Real Windows project Save As / Open dialogs, including cancel and Ctrl+S."""
import ctypes as C,ctypes.wintypes as W,json,tempfile,time
from pathlib import Path
from validate_spectrum import launch,controls,close
from validate_suite import ROOT,u,item,write,click,wait,text,find,callback,screenshot
from validate_drag import Input,Key
OUT=ROOT/'out/profiling/saveas';OUT.mkdir(parents=True,exist_ok=True)
u.GetForegroundWindow.restype=W.HWND
def chord(p,shell,keys):
 u.SetForegroundWindow(shell);wait(p,lambda:u.GetForegroundWindow()==shell,'test editor owns keyboard focus')
 try:
  for vk in keys:
   e=Input();e.kind=1;e.payload.key=Key(vk,0,0,0,0);assert u.SendInput(1,C.byref(e),C.sizeof(e))==1
 finally:
  for vk in reversed(keys):
   e=Input();e.kind=1;e.payload.key=Key(vk,0,2,0,0);assert u.SendInput(1,C.byref(e),C.sizeof(e))==1
def native_dialog(p):
 h=find(p).get('#32770');return h if h and u.IsWindowVisible(h) and 'RME' in text(h) else None
def filename_edit(dialog):
 result=[]
 @callback
 def enum(h,_):
  name=C.create_unicode_buffer(100);u.GetClassNameW(h,name,100)
  if name.value=='Edit' and u.GetDlgCtrlID(h)in(1001,1148,1152):result.append(h)
  return True
 u.EnumChildWindows(dialog,enum,0);return result[0]if result else None
def set_filename(p,dialog,path):
 edit=wait(p,lambda:filename_edit(dialog),'native filename edit');value=C.create_unicode_buffer(str(path));assert u.SendMessageW(edit,12,0,C.cast(value,C.c_void_p).value)
def accept(dialog):
 button=u.GetDlgItem(dialog,1);assert button,'native Save/Open button';u.PostMessageW(button,0xF5,0,0)
def main():
 results={}
 for backend in('vulkan','d3d12'):
  workspace=Path(tempfile.mkdtemp(prefix='rme_saveas_native_'));folder=workspace/'另存 目录';folder.mkdir()
  scene=workspace/'scene.rmscene';scene.write_text('floor 0\nspawn 0 5\nbox 0 -.1 0 6 .1 6 .3 .4 .5\n',encoding='utf-8')
  original=workspace/'原项目.rmeproj';copy=folder/'副本 中文.rmeproj';cancelled=workspace/'CancelDraft.rmeproj'
  p,log=launch(backend,workspace,scene,tag='native_saveas');shell=None;read=lambda:log.read_text(encoding='utf-8',errors='replace')
  try:
   shell,gui,view,panels=controls(p);rs=panels['spectrum'];world=panels['world']
   write(world,201,0);click(world,202);write(gui,1304,original);click(gui,1300);wait(p,original.exists,'original project saved');before=original.read_bytes()
   write(rs,1403,1);click(rs,1415);wait(p,lambda:'[spectrum]' in read(),'edited project state')
   # Exercise the real Save As button, not Save with a different text field.
   write(gui,1304,copy.as_posix());u.PostMessageW(gui,0x111,1301,0)
   dialog=wait(p,lambda:native_dialog(p),'Save As button opens native dialog')
   edit=wait(p,lambda:filename_edit(dialog),'draft filename initialized');assert '副本 中文' in text(edit),text(edit)
   set_filename(p,dialog,copy.with_suffix(''));screenshot(dialog,OUT/f'{backend}_dialog.png');accept(dialog)
   wait(p,copy.exists,'new project receives default extension');wait(p,lambda:'副本 中文.rmeproj' in text(shell),'active project switches to saved copy')
   assert original.read_bytes()==before and copy.read_bytes()!=before
   # Cancel the keyboard Save As path, then prove Ctrl+S still saves the active copy.
   write(gui,1304,'CancelDraft.rmeproj');chord(p,shell,[0x11,0x10,ord('S')]);dialog=wait(p,lambda:native_dialog(p),'Ctrl+Shift+S opens native dialog')
   u.PostMessageW(dialog,0x111,2,0);wait(p,lambda:not u.IsWindow(dialog),'Save As cancellation');assert not cancelled.exists()and'副本 中文.rmeproj'in text(shell)
   copy_before=copy.read_bytes();write(rs,1403,2);click(rs,1415);chord(p,shell,[0x11,ord('S')])
   wait(p,lambda:copy.read_bytes()!=copy_before,'Ctrl+S writes active copy after cancel');wait(p,lambda:text(item(gui,1304)).replace('\\','/')==copy.as_posix(),'successful save restores actual filename')
   assert original.read_bytes()==before and not cancelled.exists()
   # Native Open must accept the same normalized-path initialization.
   write(gui,1304,'');u.PostMessageW(gui,0x111,1302,0);dialog=wait(p,lambda:native_dialog(p),'native Open dialog')
   set_filename(p,dialog,original);accept(dialog);wait(p,lambda:'[project] opened='in read(),'native Open completes')
   wait(p,lambda:abs(float(text(item(rs,1403))))<1e-5,'original state restored');close(p,shell)
   assert p.returncode==0 and 'validationErrors=0'in read(),read()[-2500:]
  finally:
   dialog=native_dialog(p)
   if dialog:u.PostMessageW(dialog,0x111,2,0);time.sleep(.1)
   if shell and p.poll()is None:close(p,shell)
  p,log=launch(backend,workspace,file=copy,tag='saveas_restart');shell=None
  try:
   shell,gui,view,panels=controls(p);rs=panels['spectrum'];wait(p,lambda:'[project] opened='in log.read_text(encoding='utf-8',errors='replace'),'saved copy opens after restart')
   assert abs(float(text(item(rs,1403)))-2)<1e-5;close(p,shell);assert p.returncode==0 and 'validationErrors=0'in log.read_text(encoding='utf-8',errors='replace')
  finally:
   if shell and p.poll()is None:close(p,shell)
  results[backend]={'native_save_as_button':True,'unicode_and_spaces':True,'forward_slash_draft':True,'extension_added':True,'original_unchanged':True,'cancel_shortcut':True,'ctrl_s_active_copy':True,'native_open':True,'restart':True,'validation_errors':0}
 (OUT/'report.json').write_text(json.dumps(results,indent=2),encoding='utf-8');print(json.dumps(results,indent=2))
if __name__=='__main__':main()
