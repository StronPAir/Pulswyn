"""Sample CPU and private/shared memory in disposable Qt profiles."""
import os, json, subprocess, time, tempfile
from pathlib import Path
os.chdir(Path(__file__).resolve().parents[1])
for label,exe,wall in [('legacy','build/previous',0),('signature','build/soundpad-native',0),('aurora','build/soundpad-native',1),('video','build/soundpad-native',7),('hidden','build/soundpad-native',0),('play','build/soundpad-native',0),('online','build/soundpad-native',0)]:
 if os.getenv("PULSWYN_BENCH") and label!=os.getenv("PULSWYN_BENCH"):continue
 if not Path(exe).exists():continue
 with tempfile.TemporaryDirectory() as tmp:
  env=dict(os.environ,XDG_CONFIG_HOME=tmp,XDG_DATA_HOME=tmp,XDG_CACHE_HOME=tmp,SPN_SOURCE='none',SPN_TARGET='none',SPN_SINK='none',SPN_INSTANCE='-bench'+str(os.getpid()),QT_QPA_PLATFORM='offscreen')
  env.pop('HYPRLAND_INSTANCE_SIGNATURE',None)
  d=Path(tmp)/'SoundpadNative'
  d.mkdir()
  theme=json.dumps({'wall':wall,'file':str(Path('build/demo.mp4').absolute())})
  (d/'SoundpadNative.conf').write_text('[visual]\ntheme='+json.dumps(theme)+'\n[motion]\nfrequency=2\n')
  p=subprocess.Popen([exe]+([label] if label in ('hidden','online') else []),env=env)
  try:
   for _ in range(60):
    if Path(env["XDG_RUNTIME_DIR"],"soundpad-native"+env["SPN_INSTANCE"]+".rc").exists():break
    time.sleep(.5)
   subprocess.run([exe,"-rc","GetSoundFileCount()"],env=env,timeout=30,stdout=subprocess.DEVNULL)
   time.sleep(4)
   if label=='play':subprocess.run([exe,'play','1'],env=env,timeout=10)
   proc=Path('/proc')/str(p.pid)
   def ticks():return sum(map(int,(proc/'stat').read_text().split()[13:15]))
   start=time.monotonic()
   a=ticks()
   time.sleep(6)
   cpu=100*(ticks()-a)/os.sysconf('SC_CLK_TCK')/(time.monotonic()-start)
   print(label,round(cpu,2),*[x for x in (proc/'smaps_rollup').read_text().splitlines() if x.startswith(('Pss:','Rss:'))],flush=True)
  finally:
   subprocess.run([exe,'quit'],env=env,timeout=10)
   try:p.wait(timeout=12)
   except subprocess.TimeoutExpired:
    p.terminate()
    p.wait(timeout=10)
