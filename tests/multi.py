import sys,wave
import numpy as np
with wave.open(sys.argv[2]) as f:
    ref=np.frombuffer(f.readframes(f.getnframes()),'<i2')/32768
mode=int(sys.argv[1])
start={}
for port,mask,own,foreign,amplitude in [('mic',2,440,770,.035),('mic2',2,770,440,.035),('speaker',1,2100,440,.07)]:
    y=np.fromfile(port+'.raw',dtype='<f4').astype(float)
    y=y[-120000:]
    assert len(y)==120000
    t=np.arange(len(y))/48000
    def phasor(freq):
        return np.exp(2j*np.pi*freq*t)
    def level(freq):
        return 2*abs(np.mean(y*phasor(freq)))
    tone=level(own)
    leakage=level(foreign)
    y-=2*np.real(np.mean(y*phasor(own).conj())*phasor(own))
    n=2**(len(y)+len(ref)).bit_length()
    c=np.fft.irfft(np.fft.rfft(y,n)*np.fft.rfft(ref,n).conj(),n)
    gain=c.max()/np.sum(ref**2)
    rho=c.max()/max(1e-8,np.sqrt(np.sum(ref**2)*np.sum(y**2)))
    print(mode,port,f'tone={tone:.5f} leakage={leakage:.6f} gain={gain:.4f} correlation={rho:.5f}')
    start[port]=c.argmax()
    if mode==5 and port.startswith('mic'):
        assert np.isfinite(y).all() and np.max(np.abs(np.fromfile(port+".raw",dtype="<f4")))<1.001 and np.mean(np.abs(y)>.94)>.7
        continue
    if mode==6 and port.startswith('mic'):
        assert tone<.014 and leakage<.003 and rho>.95
        continue
    if mode==4 and port.startswith('mic'):
        assert .68<gain<.74 and rho>.95
        continue
    assert abs(tone-amplitude)<.006 and leakage<.003
    if (mode if mode<=3 else 1 if mode==8 else 3)&mask:
        assert rho>.95 and .31<gain<.40
    else:
        assert gain<.002

if mode==7: assert abs(int(start["mic"])-int(start["speaker"])-4800)<10,start
