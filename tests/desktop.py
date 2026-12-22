"""Measure desktop activation and idle costs. Leaves the window running."""
from pathlib import Path
import json,os,subprocess as sp,time
app=Path.home()/'.local/bin/soundpad-native'
desktop=Path.home()/'.local/share/applications/soundpad-native.desktop'
def clients():
 return [x for x in json.loads(sp.check_output(['hyprctl','-j','clients'])) if x['class'] in ('SoundpadNative','soundpad-native') or x['title']=='Pulswyn']
def bench():
 start=time.monotonic()
 sp.run(['gio','launch',desktop],check=True)
 for i in range(160):
  l=clients()
  if l:break
  time.sleep(.15)
 if len(l)!=1: raise RuntimeError(l)
 w=l[0]
 print('desktop-to-mapped',time.monotonic()-start,'s',w['pid'],w['class'],w['size'],flush=True)
 time.sleep(2)
 start=time.monotonic()
 sp.run([app],check=True)
 print('second launch',time.monotonic()-start,'s',flush=True)
 assert [x['pid'] for x in clients()]==[w['pid']]
 proc=Path('/proc')/str(w['pid'])
 def cpu():
  data=(proc/'stat').read_text().split()
  return sum(map(int,data[13:15]))/os.sysconf('SC_CLK_TCK')
 start=time.monotonic()
 a=cpu()
 time.sleep(10)
 print('idle cpu %',(cpu()-a)*100/(time.monotonic()-start),flush=True)
 print(*[s for s in (proc/'smaps_rollup').read_text().splitlines() if s.startswith(('Rss:','Pss:'))],flush=True)
 print('geometry',w['at'],w['size'])
if __name__=='__main__':bench()
