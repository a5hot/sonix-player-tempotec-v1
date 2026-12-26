"""Walks the emulator through some taps and saves screenshots.

    python3 tools/nur-emu/walk.py BASE OUT 'tag|Language|steps' ...

BASE holds the sample card (BASE/sd/Music/...); every walk gets its own copy,
removed afterwards. Screenshots land in OUT as tag_name.png. Steps, separated
by spaces:

    tap:x,y  drag:x0,y0,x1,y1  key:name  wait:seconds  shot:name

Several walks run side by side. See docs/nur/HANDOFF.md for useful places to
tap. Quote the walks: the shell takes | for a pipe otherwise.
"""
import os,shutil,sys,tempfile,time
from concurrent.futures import ThreadPoolExecutor
sys.dont_write_bytecode=True
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
from drv import Emu
def walk(base,out,spec):
    tag,lang,steps=spec.split('|'); top=tempfile.mkdtemp(prefix='nur-'); run=top+'/run'
    try:
        shutil.copytree(base,run); e=Emu(run,lang=lang); time.sleep(3)
        try:
            for s in steps.split():
                k,_,v=s.partition(':')
                if k in('tap','drag'): getattr(e,k)(*map(int,v.split(',')))
                elif k=='key': e.key(v)
                elif k=='wait': time.sleep(float(v))
                elif k=='shot': e.shot(v); shutil.copy(f'{run}/{v}.png',f'{out}/{tag}_{v}.png')
                else: raise SystemExit(f'unknown step {s}')
            return tag,e.alive(),'' if e.alive() else e.log()[-600:]
        finally: e.close()
    finally: shutil.rmtree(top,ignore_errors=True)
if __name__=='__main__':
    if len(sys.argv)<4: raise SystemExit(__doc__)
    base,out=sys.argv[1:3]; os.makedirs(out,exist_ok=True); ok=True
    with ThreadPoolExecutor(6) as x:
        for tag,alive,log in x.map(lambda s:walk(base,out,s),sys.argv[3:]):
            print(tag,'ok' if alive else 'DIED '+log); ok&=alive
    sys.exit(not ok)
