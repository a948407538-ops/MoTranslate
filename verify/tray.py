import ctypes as c,ctypes.wintypes as w,os,subprocess,time,tempfile,json
from pathlib import Path
u=c.windll.user32;root=Path.cwd();u.FindWindowW.argtypes=[w.LPCWSTR,w.LPCWSTR];u.FindWindowW.restype=w.HWND
u.GetDlgItem.argtypes=[w.HWND,c.c_int];u.GetDlgItem.restype=w.HWND

def win(cls,title=None):return u.FindWindowW(cls,title)
def until(check,sec=8):
 end=time.monotonic()+sec
 while time.monotonic()<end:
  result=check()
  if result:return result
  time.sleep(.05)
 raise RuntimeError('window condition timeout')
assert not win('MoNativeHost')
with tempfile.TemporaryDirectory() as d:
 cfg=Path(d)/'MoTranslate';cfg.mkdir();(cfg/'options.json').write_text(json.dumps({'keys':['Ctrl+Alt+Shift+F'+str(i) for i in range(21,25)]}))
 p=subprocess.Popen([root/'verify/failed-tray.exe'],env=dict(os.environ,LOCALAPPDATA=d));host=None
 try:
  host=until(lambda:win('MoNativeHost'));pid=w.DWORD();u.GetWindowThreadProcessId(host,c.byref(pid));assert pid.value==p.pid
  def fallback():return win('#32770','墨译 · 备用窗口')
  def cycle():
   h=until(fallback);assert all(u.GetDlgItem(h,i) for i in (702,703,704,705));print('fallback ready')
   assert not u.RegisterHotKey(None,912,16391,132)
   u.PostMessageW(h,0x111,704,0);until(lambda:not fallback());assert p.poll() is None;print('tray recovered')
  cycle();u.PostMessageW(host,u.RegisterWindowMessageW('TaskbarCreated'),0,0);cycle()
 finally:
  if host:u.PostMessageW(host,16,0,0)
  try:p.wait(timeout=5)
  except subprocess.TimeoutExpired:p.terminate();p.wait()
 assert p.returncode==0
print('PASS retry, usable fallback, hotkeys, Explorer broadcast, recovery')
