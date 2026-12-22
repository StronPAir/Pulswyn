"""Desktop state and CLI round trip. No playback and no saved microphone data."""
import tempfile,json,os,subprocess as sp,time
from pathlib import Path
os.chdir(Path(__file__).resolve().parents[1])
# Re-enter with a temporary home and private PipeWire server.
if not os.environ.get('PIPEWIRE_REMOTE','').startswith('spn-sandbox-'):
    os.execlp('bash', 'bash', '-ec', 'source tests/sandbox.sh; python "$1"', 'sandbox', str(Path(__file__).resolve()))
binary=Path('build/soundpad-native')
with tempfile.TemporaryDirectory() as tmp:
    env=dict(os.environ,XDG_CONFIG_HOME=tmp,XDG_CACHE_HOME=tmp,XDG_DATA_HOME=tmp,SPN_INSTANCE='librarytest',SPN_TARGET='no_capture',SPN_SOURCE='none',SPN_SINK='none',QT_QPA_PLATFORM='offscreen')
    db=Path(tmp)/'SoundpadNative/SoundpadNative/library.json'
    def read(n):
        for i in range(300):
            if db.exists():
                a=json.loads(db.read_text())['rows']
                if len(a)==n:return a
            time.sleep(.2)
        raise RuntimeError('library '+str(db))
    def cmd(*args):sp.run([binary,*args],env=env,check=True,timeout=60)
    p=sp.Popen([binary,'hidden'],env=env)
    try:
        base=read(6)
        print([(a['name'],a['seconds']) for a in base],flush=True)
        assert all(x['seconds']>0 and x['cat']=='' and x['name'] in {'Bloom','Bubbles','Impact','Lift','Ricochet','Stumble'} for x in base)
        cmd('mode','2')
        spl=Path(tmp)/'test.spl'
        import shutil
        shutil.copyfile('sounds/Bloom.mp3', Path(tmp)/'added.mp3')
        spl.write_text('<Soundlist><Sound url="added.mp3" title="Sample"/><Categories><Category name="Мои звуки"><Sound id="0"/></Category></Categories></Soundlist>',encoding='utf-8')
        cmd('import',spl)
        full=read(7)
        assert all(x['cat']=='Мои звуки' for x in full[6:])
        cmd('quit')
        assert p.wait(30)==0
        assert 'output=2' in (Path(tmp)/'SoundpadNative/SoundpadNative.conf').read_text()
        p=sp.Popen([binary,'hidden'],env=env)
        time.sleep(3)
        cmd('mode')
        cmd('quit')
        assert p.wait(30)==0
        assert 'output=3' in (Path(tmp)/'SoundpadNative/SoundpadNative.conf').read_text()
        assert full==read(7)
        print('SPL, settings, library and restart OK')
    finally:
        if p.poll() is None:p.terminate()
