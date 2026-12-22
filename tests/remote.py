import os,subprocess as sp,tempfile,socket,time,xml.etree.ElementTree as ET
from pathlib import Path
os.chdir(Path(__file__).resolve().parents[1])
# Re-enter with a temporary home and private PipeWire server.
if not os.environ.get('PIPEWIRE_REMOTE','').startswith('spn-sandbox-'):
    os.execlp('bash', 'bash', '-ec', 'source tests/sandbox.sh; python "$1"', 'sandbox', str(Path(__file__).resolve()))
exe='build/soundpad-native'
with tempfile.TemporaryDirectory() as d:
 env=dict(os.environ, XDG_CONFIG_HOME=d,XDG_DATA_HOME=d,XDG_CACHE_HOME=d,SPN_SOURCE='none',SPN_TARGET='none',SPN_SINK='none',SPN_INSTANCE='-test'+str(os.getpid()),QT_QPA_PLATFORM='offscreen')
 addr=env['XDG_RUNTIME_DIR']+'/soundpad-native'+env['SPN_INSTANCE']+'.rc'
 p=sp.Popen([exe,'hidden'],env=env)
 def cli(*a):
  return sp.check_output([exe,*a],env=env,timeout=12).decode().strip()
 def wait(fn):
  end=time.monotonic()+35
  while not fn():
   assert time.monotonic()<end and p.poll() is None
   time.sleep(.05)
 try:
  wait(lambda: os.path.exists(addr))
  s=socket.socket(socket.AF_UNIX)
  s.settimeout(8)
  s.connect(addr)
  f=s.makefile('rb')
  def rc(c,expected=None):
   s.sendall((c+'\n').encode())
   v=f.readline().decode().strip()
   if expected is not None:assert v==expected,(c,v)
   return v
  wait(lambda:rc('GetSoundFileCount()')=='6')
  assert cli('-rc','GetSoundFileCount()')=='6'
  assert len(ET.fromstring(rc('GetSoundlist()')).findall('Sound'))==6
  rc('SetVolume(88)','R-200')
  rc('GetVolume()','88')
  rc('SetVolume(201)','R-400')
  rc('DoAddCategory("Проверка & тест")','R-200')
  assert 'Проверка &amp; тест' in rc('GetCategories(true,true)')
  ET.fromstring(rc('GetCategories(true,true)'))
  for cmd in ['DoSearch("Bloom")','DoSelectIndex(1)','DoRemoveSelectedEntries(false)','DoUndo()','DoResetSearch()','DoToggleMute()','DoToggleMute()','DoPlaySound(1,true,false)']:rc(cmd,'R-200')
  wait(lambda:int(rc('GetPlaybackDurationInMs()'))>0)
  for cmd in ['DoTogglePause()','DoSeekMs(5)','DoJumpMs(10)','DoTogglePause()','DoStopSound()']:rc(cmd,'R-200')
  rc('GetPlayStatus()','STOPPED')
  rc('GetSoundFileCount()','6')
  rc('DoPlaySound(9000)','R-404')
  print('CLI, persistent socket, XML, category, volume, search, remove, undo, mute, pause, seek and stop passed')
 finally:
  if p.poll() is None:
   if os.path.exists(addr):cli('quit')
   else:p.terminate()
   p.wait(timeout=10)
