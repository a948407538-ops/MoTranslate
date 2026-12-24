from pathlib import Path
import ctypes as c, ctypes.wintypes as w, time, subprocess,os,json,sys
base=Path.cwd();exe=base/'bin'/'MoTranslate.exe';user=base/'verify'/'mock-user';d=user/'MoTranslate';d.mkdir(exist_ok=True,parents=True)
keys=['Ctrl+Alt+Shift+F21','Ctrl+Alt+Shift+F22','Ctrl+Alt+Shift+F23','Ctrl+Alt+Shift+F24']
(d/'options.json').write_text(json.dumps({'keys':keys+['F16']}))
u=c.windll.user32;u.FindWindowW.restype=w.HWND;u.FindWindowW.argtypes=[w.LPCWSTR,w.LPCWSTR];u.GetDlgItem.restype=w.HWND;u.GetDlgItem.argtypes=[w.HWND,c.c_int]
def wait(cls,title=None):
 end=time.perf_counter()+6
 while time.perf_counter()<end:
  h=u.FindWindowW(cls,title);pid=w.DWORD()
  if h and u.GetWindowThreadProcessId(h,c.byref(pid)) and pid.value==p.pid:return h
  if p.poll()!=None:raise RuntimeError(p.returncode)
  time.sleep(.01)
 raise RuntimeError('timeout: '+cls)
assert not u.FindWindowW('MoNativeHost',None)
start=time.perf_counter();p=subprocess.Popen([exe],env=dict(os.environ,LOCALAPPDATA=str(user)));host=None
try:
 host=wait('MoNativeHost');print('host window ms',round((time.perf_counter()-start)*1000))
 def sample():
  raw=subprocess.check_output(['powershell.exe','-NoProfile','-Command',f'$p=Get-Process -Id {p.pid}; $p.WorkingSet64; $p.TotalProcessorTime.Ticks'],encoding='ascii');return list(map(int,raw.split()))
 a=sample();time.sleep(1);b=sample();print('working set MiB',round(b[0]/1048576,2),'cpu time delta ms',(b[1]-a[1])/10000)
 for i in range(4):
  flag=u.RegisterHotKey(None,800+i,16391,132+i)
  if flag:u.UnregisterHotKey(None,800+i)
  assert not flag,('key unavailable',i)
 u.PostMessageW(host,0x800c,0,0);h=wait('#32770','墨译 · 设置');print('dialog',h)
 for k in range(4):
  edit=u.GetDlgItem(h,110+k);assert edit
  value=u.SendMessageW(edit,0x402,0,0);print('key',k,hex(value));assert value&255==132+k
 assert not u.GetDlgItem(h,114)
 u.SendMessageW(h,0x111,1,0)
 assert json.loads((d/'native.json').read_text())['keys']==keys
 print('hotkeys and native settings PASS')
finally:
 if host:u.PostMessageW(host,0x10,0,0)
 try:p.wait(timeout=5)
 except subprocess.TimeoutExpired:p.terminate();p.wait()
