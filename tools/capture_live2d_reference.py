"""Capture only the official reference process's client window, then close that process."""
import ctypes as C,ctypes.wintypes as W,subprocess,time
from pathlib import Path
from PIL import Image
ROOT=Path(__file__).resolve().parents[1];OUT=ROOT/'out/profiling/live2d';OUT.mkdir(parents=True,exist_ok=True)
u=C.windll.user32;g=C.windll.gdi32
u.SetProcessDPIAware();u.GetDC.restype=W.HDC;g.CreateCompatibleDC.restype=W.HDC;g.CreateCompatibleBitmap.restype=W.HBITMAP;g.SelectObject.restype=W.HANDLE
u.GetDC.argtypes=[W.HWND];u.ReleaseDC.argtypes=[W.HWND,W.HDC]
g.CreateCompatibleDC.argtypes=[W.HDC];g.CreateCompatibleBitmap.argtypes=[W.HDC,C.c_int,C.c_int];g.SelectObject.argtypes=[W.HDC,W.HANDLE];g.DeleteObject.argtypes=[W.HANDLE];g.DeleteDC.argtypes=[W.HDC]
g.BitBlt.argtypes=[W.HDC,C.c_int,C.c_int,C.c_int,C.c_int,W.HDC,C.c_int,C.c_int,W.DWORD]
g.GetDIBits.argtypes=[W.HDC,W.HBITMAP,W.UINT,W.UINT,C.c_void_p,C.c_void_p,W.UINT]
class Header(C.Structure):_fields_=[('size',W.DWORD),('width',W.LONG),('height',W.LONG),('planes',W.WORD),('bits',W.WORD),('compression',W.DWORD),('imageSize',W.DWORD),('xp',W.LONG),('yp',W.LONG),('used',W.DWORD),('important',W.DWORD)]
with (OUT/'official.log').open('w',encoding='utf-8') as log:
 p=subprocess.Popen([str(ROOT/'build_msvc/live2d_reference.exe')],cwd=ROOT/'build_msvc',stdout=log,stderr=subprocess.STDOUT,creationflags=0x08000000)
 hwnd=None
 callback=C.WINFUNCTYPE(W.BOOL,W.HWND,W.LPARAM)
 @callback
 def enum(h,l):
  global hwnd
  pid=W.DWORD();u.GetWindowThreadProcessId(h,C.byref(pid))
  if pid.value==p.pid and u.IsWindowVisible(h):hwnd=h;return False
  return True
 try:
  end=time.monotonic()+25
  while not hwnd and time.monotonic()<end:
   if p.poll() is not None:raise RuntimeError('official sample exited; read official.log')
   u.EnumWindows(enum,0);time.sleep(.1)
  if not hwnd:raise RuntimeError('official window not found')
  u.SetWindowPos(hwnd,None,60,60,1000,760,0x10);time.sleep(3)
  area=W.RECT();u.GetClientRect(hwnd,C.byref(area));w,h=area.right,area.bottom
  dc=u.GetDC(hwnd);mem=g.CreateCompatibleDC(dc);bitmap=g.CreateCompatibleBitmap(dc,w,h);old=g.SelectObject(mem,bitmap)
  if not g.BitBlt(mem,0,0,w,h,dc,0,0,0x00CC0020):raise RuntimeError('BitBlt failed')
  header=Header(C.sizeof(Header),w,-h,1,32,0,w*h*4,0,0,0,0);data=C.create_string_buffer(w*h*4)
  g.SelectObject(mem,old)
  if g.GetDIBits(mem,bitmap,0,h,data,C.byref(header),0)!=h:raise RuntimeError('GetDIBits failed')
  image=Image.frombytes('RGB',(w,h),data.raw,'raw','BGRX');image.save(OUT/'official.png');print('official capture:',w,h,image.getextrema())
  g.DeleteObject(bitmap);g.DeleteDC(mem);u.ReleaseDC(hwnd,dc)
 finally:
  if hwnd:u.PostMessageW(hwnd,0x0010,0,0)
  try:p.wait(timeout=10)
  except subprocess.TimeoutExpired:p.terminate();p.wait(timeout=5)
