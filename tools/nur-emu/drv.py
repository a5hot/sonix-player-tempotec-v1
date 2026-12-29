"""Drives the native emulator over its socket. See docs/nur/HANDOFF.md."""
import os,socket,struct,subprocess,threading,time,json,signal
from PIL import Image
R=os.path.abspath(os.path.join(os.path.dirname(__file__),'..','..'))+'/'
BIN=R+'sonix-player/sonix_player_web'
class Emu:
    def __init__(s,run,cwd=None,lang='English',extra='',keep=False,env=None):
        s.run=run; os.makedirs(run+'/sd/Music',exist_ok=True)
        cfg=run+'/device_config.ini'
        if not(keep and os.path.exists(cfg)):
            open(cfg,'w').write(f'[ui]\nlanguage={lang}\n[clock]\nconfigured=true\nautomatic=false\nutc_offset_minutes=0\n[system]\nscreenshots=true\n{extra}\n')
        open(run+'/cap','w').write('82\n'); open(run+'/stat','w').write('Discharging\n')
        sk=run+'/s.sock'
        if os.path.exists(sk): os.unlink(sk)
        s.srv=socket.socket(socket.AF_UNIX); s.srv.bind(sk); s.srv.listen(1); s.srv.settimeout(20)
        e=dict(os.environ,SONIX_WEB_EMU_SOCK=sk,SONIX_PANEL='v1',SONIX_SD_ROOT=run+'/sd',SONIX_CONFIG=cfg,SONIX_EBOOK_CONFIG=run+'/ebook.ini',SONIX_BATTERY_CAPACITY=run+'/cap',SONIX_BATTERY_STATUS=run+'/stat',HOME=run,**(env or {}))
        s.logp=run+'/log.txt'; s.logf=open(s.logp,'wb')
        s.p=subprocess.Popen(['nice','-n','10',BIN],cwd=cwd or R+'sonix-packer/assets/V1',env=e,stdout=s.logf,stderr=subprocess.STDOUT)
        s.c,_=s.srv.accept(); s.frame=None; s.nf=0; s.ev=[]
        threading.Thread(target=s._rd,daemon=True).start()
    def _get(s,n):
        b=b''
        while len(b)<n:
            x=s.c.recv(min(65536,n-len(b)))
            if not x: raise EOFError
            b+=x
        return b
    def _rd(s):
        try:
            while 1:
                t,l=struct.unpack('>BI',s._get(5)); b=s._get(l)
                if t==1: s.frame=b; s.nf+=1
                elif t==2: s.ev.append(b.decode('utf8','replace'))
        except (EOFError,OSError): pass
    def cmd(s,l): s.c.sendall((l+'\n').encode())
    def tap(s,x,y,hold=.07,wait=.7): s.cmd(f'P {x} {y} 1'); time.sleep(hold); s.cmd(f'P {x} {y} 0'); time.sleep(wait)
    def drag(s,x0,y0,x1,y1,t=.3,wait=.7,release=True,rest=.05): # rest=.5: the page does not coast on
        s.cmd(f'P {x0} {y0} 1'); n=max(4,int(t/.02))
        for i in range(1,n+1): time.sleep(t/n); s.cmd(f'P {x0+(x1-x0)*i//n} {y0+(y1-y0)*i//n} 1')
        if release: time.sleep(rest); s.cmd(f'P {x1} {y1} 0')
        time.sleep(wait)
    def key(s,k,hold=.08,wait=.7): s.cmd(f'K {k} 1'); time.sleep(hold); s.cmd(f'K {k} 0'); time.sleep(wait)
    def img(s):
        b=s.frame; w,h=struct.unpack('>HH',b[:4]); return Image.frombytes('RGB',(w,h),b[4:],'raw','BGR;16')
    def shot(s,n,wait=0): time.sleep(wait); s.img().save(f'{s.run}/{n}.png')
    def log(s): return open(s.logp,errors='replace').read()
    def alive(s): return s.p.poll() is None
    def close(s):
        try: s.cmd('Q'); s.p.wait(6)
        except Exception: s.p.kill()
        s.srv.close()
def sheet(paths,out,scale=1,gap=10,bg=(24,24,24),cols=None):
    ims=[Image.open(p) for p in paths]; cols=cols or len(ims); w=max(i.width for i in ims); h=max(i.height for i in ims); rows=-(-len(ims)//cols)
    o=Image.new('RGB',(cols*(w+gap)+gap,rows*(h+gap)+gap),bg)
    for k,i in enumerate(ims): o.paste(i,(gap+k%cols*(w+gap),gap+k//cols*(h+gap)))
    if scale!=1: o=o.resize((o.width*scale,o.height*scale),Image.NEAREST)
    o.save(out)
