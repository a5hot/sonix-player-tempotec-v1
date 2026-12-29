"""Plugs a pretend USB DAC into the emulator and times the interface.

    python3 tools/nur-emu/usbdac.py OUT [--limit SECONDS]

A device can sit on the USB-C port and not answer: a DAC with an empty battery
or its power off, for one. Each question then waits out the kernel's one-second
timeout. The interface must go on drawing meanwhile. Each scene here taps from
page to page and reports the longest time without a new picture; more than
--limit is a failure. Screenshots and logs land in OUT.
"""
import argparse,math,os,shutil,struct,sys,tempfile,time,wave
sys.dont_write_bytecode=True
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
import drv
SILENT='1000 110 1000 110'
OTHER=dict(vid='1234',pid='5678',product='USB Audio DAC')
class Dac:
    """The folder webemu_alsa.c reads in place of /sys."""
    def __init__(s,run):
        s.sys=run+'/sys'
        for d in('sound','usb','platform'): os.makedirs(f'{s.sys}/{d}')
        s.put('tcs1421_cfg','NormalDRP\n'); s.fault('')
    def put(s,name,text): open(f'{s.sys}/{name}','w').write(text)
    def fault(s,text): s.put('fault',text)
    def plug(s,vid='245f',pid='0819',product='Mojo 2'):
        for d in('usb/1-1/1-1:1.0','usb/1-1:1.0','sound/new'): os.makedirs(f'{s.sys}/{d}')
        for k,v in(('idVendor',vid),('idProduct',pid),('product',product)): s.put(f'usb/1-1/{k}',v+'\n')
        s.put('usb/1-1:1.0/bInterfaceClass','01\n'); s.put('sound/new/id',product.replace(' ','')+'\n')
        os.symlink(f'{s.sys}/usb/1-1/1-1:1.0',f'{s.sys}/sound/new/device')
        s.put('sound/pcmC1D0p',''); os.rename(f'{s.sys}/sound/new',f'{s.sys}/sound/card1')
    def unplug(s):
        os.unlink(f'{s.sys}/sound/pcmC1D0p')
        for d in('sound/card1','usb/1-1','usb/1-1:1.0'): shutil.rmtree(f'{s.sys}/{d}')
class Emu(drv.Emu):
    def _rd(s):
        s.times=[]; s.lastn=0
        import threading
        def watch():
            while s.alive():
                if s.nf!=s.lastn: s.lastn=s.nf; s.times.append(time.time())
                time.sleep(.005)
        threading.Thread(target=watch,daemon=True).start()
        super()._rd()
def longest_gap(e,secs):
    """Taps Settings and back for `secs`, then waits for one more picture."""
    began=time.time(); i=0
    while time.time()-began<secs:
        e.tap(*((178,265),(22,48))[i%2],hold=.05,wait=.35); i+=1
    end=time.time(); limit=end+120
    while not(e.times and e.times[-1]>end) and time.time()<limit and e.alive():
        e.tap(*((178,265),(22,48))[i%2],hold=.05,wait=.35); i+=1
    if i%2: e.tap(22,48,wait=.6)
    t=[began]+[x for x in e.times if x>began]+[time.time()]
    return max(b-a for a,b in zip(t,t[1:]))
def tone(path,secs=120,rate=44100):
    with wave.open(path,'wb') as w:
        w.setnchannels(2); w.setsampwidth(2); w.setframerate(rate)
        one=b''.join(struct.pack('<hh',*[int(6000*math.sin(2*math.pi*441*i/rate))]*2) for i in range(rate))
        w.writeframes(one*secs)
def start(extra=''):
    top=tempfile.mkdtemp(prefix='nur-usb-'); run=top+'/run'; os.makedirs(run+'/sd/Music')
    tone(run+'/sd/Music/tone.wav'); dac=Dac(run)
    def go():
        began=time.time(); e=Emu(run,env={'SONIX_EMU_SYS':dac.sys},extra=extra)
        while not e.frame and time.time()-began<120: time.sleep(.01)
        return e,time.time()-began
    return top,dac,go
def play_first_track(e):
    e.tap(62,73); e.tap(120,257); time.sleep(1); e.tap(174,241); time.sleep(4); e.tap(120,282)
    e.tap(62,100,wait=1); e.shot('tracks'); e.tap(120,110,wait=3)
def main():
    a=argparse.ArgumentParser(); a.add_argument('out'); a.add_argument('--limit',type=float,default=1.5); a=a.parse_args()
    os.makedirs(a.out,exist_ok=True); bad=[]
    def report(name,secs):
        ok=secs<=a.limit; print(f'{"ok  " if ok else "SLOW"} {name}: {secs:.1f} s',flush=True)
        if not ok: bad.append(name)
    def scene(name,body,extra=''):
        top,dac,go=start(extra); e=None
        try:
            def shot(n): e.shot(n); shutil.copy(f'{e.run}/{n}.png',f'{a.out}/{name}_{n}.png')
            if name=='boot':
                e,secs=go(); report('first picture, nothing connected',secs); e.close()
                dac.fault(SILENT); dac.plug(**OTHER); e,secs=go(); report('first picture, silent DAC on the port',secs)
                report('using the player after that',longest_gap(e,8))
            else: e,_=go(); time.sleep(2); body(e,dac,shot)
            if not e.alive(): print('DIED',name); bad.append(name)
        finally:
            if e:
                open(f'{a.out}/{name}.log','w').write(e.log()); e.close()
            shutil.rmtree(top,ignore_errors=True)
    def mojo(e,dac,shot):
        dac.plug(); time.sleep(2.2); shot('ask'); e.tap(170,235,wait=1); shot('answered')
        dac.unplug(); time.sleep(4.5); shot('unplugged'); dac.plug(); time.sleep(1); shot('again')
        report('Mojo 2 plugged in twice',longest_gap(e,4))
    def healthy(e,dac,shot):
        dac.plug(**OTHER); time.sleep(.7); shot('connected'); report('healthy DAC plugged in',longest_gap(e,4))
        dac.unplug(); time.sleep(1.2); shot('unplugged')
    def silent(e,dac,shot):
        dac.fault(SILENT); dac.plug(**OTHER); report('silent DAC plugged in',longest_gap(e,8)); shot('after')
    def slow(e,dac,shot):
        dac.fault('60 0 0 0'); dac.plug(**OTHER); report('DAC that answers slowly',longest_gap(e,12)); shot('after')
    def unpause(e,dac,shot):
        dac.plug(**OTHER); time.sleep(5); play_first_track(e); shot('playing')
        if "PCM open on 'plughw:1" not in e.log(): print('NOT PLAYING'); bad.append('no track')
        e.key('play'); time.sleep(6.5); shot('paused') # past PAUSED_DEVICE_CLOSE_MS
        for _ in range(4): e.tap(22,48)
        shot('home'); dac.fault(SILENT); e.key('play',wait=.1)
        report('play pressed, DAC stopped answering',longest_gap(e,14)); shot('after')
    scene('boot',None); scene('mojo',mojo); scene('healthy',healthy); scene('silent',silent); scene('slow',slow); scene('unpause',unpause)
    sys.exit(bool(bad))
if __name__=='__main__': main()
