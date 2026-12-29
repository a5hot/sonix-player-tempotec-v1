"""The cast page with a pretend Denon receiver in standby.

    python3 tools/nur-emu/receiver.py OUT [Language]

Needs an interface called wlan0 (sudo ip link add wlan0 type dummy; it wants an
address and to be up); a stand-in wpa_cli says that it is connected. The
receiver is the one of tests/run_dlna_cast_tests.py. Screenshots and the log
land in OUT; the exit code says whether play switched the receiver on and the
row switched it off.
"""
import os,shutil,sys,tempfile,time
sys.dont_write_bytecode=True
HERE=os.path.dirname(os.path.abspath(__file__))
out=os.path.abspath(sys.argv[1]); lang=sys.argv[2] if len(sys.argv)>2 else 'English'
sys.argv=[sys.argv[0],'/nonexistent/driver']
sys.path[:0]=[HERE,HERE+'/../../sonix-player/tests']
import drv,usbdac
import run_dlna_cast_tests as cast
NAME='Denon AVR-X2800H'
cast.SAME_NAME_DEVICE_XML=cast.SAME_NAME_DEVICE_XML.replace(cast.SAME_NAME_RENDERER,NAME)
cast.DEVICE_XML=cast.SELF_DEVICE_XML='' # the only one that is found
os.makedirs(out,exist_ok=True)
top=tempfile.mkdtemp(prefix='nur-cast-'); run=top+'/run'; os.makedirs(run+'/sd/Music'); os.makedirs(top+'/bin')
usbdac.tone(run+'/sd/Music/tone.wav')
with open(top+'/bin/wpa_cli','w') as f:
    f.write('#!/bin/sh\ncase "$*" in\n*status*) printf "wpa_state=COMPLETED\\nssid=Home\\nip_address=10.77.0.1\\naddress=02:00:00:00:00:01\\nfreq=5180\\n";;\n'
            '*signal_poll*) printf "RSSI=-50\\n";;\n*) echo OK;;\nesac\n')
os.chmod(top+'/bin/wpa_cli',0o755)
amp=cast.FakeRenderer('http-get:*:audio/wav:*,http-get:*:audio/x-wav:*,http-get:*:audio/flac:*'); amp.start()
def acts():
    with amp.lock: return [a for a in amp.actions if not a.startswith('Get')]
def until(what,seconds=20):
    end=time.time()+seconds
    while time.time()<end:
        if what(): return True
        time.sleep(.1)
    return False
e=drv.Emu(run,lang=lang,extra='[wireless]\nwifi=1',env={'PATH':top+'/bin:'+os.environ['PATH']}); ok=True
def shot(n): e.shot(n); shutil.copy(f'{run}/{n}.png',f'{out}/{lang}_{n}.png')
def check(name,good):
    global ok; ok&=good; print('ok  ' if good else 'FAIL',name,acts(),flush=True)
try:
    time.sleep(3); usbdac.play_first_track(e); shot('1_playing')
    e.tap(24,28)
    e.drag(120,280,120,120,wait=1.2) # up: home
    e.tap(62,168,wait=1); shot('2_wireless'); e.tap(178,265,wait=1); shot('3_dlna')
    e.tap(212,48,wait=1); shot('4_cast'); e.tap(120,94,wait=8); shot('5_found')
    amp.power='STANDBY'
    e.tap(120,222,wait=3); shot('6_chosen')
    e.tap(120,285); check('play switches the receiver on, then sends the track',
                          until(lambda:'Play' in acts()) and acts()==['PowerOn','SetAVTransportURI','Play'])
    time.sleep(4); shot('7_casting'); e.drag(120,280,120,120,wait=1.2,rest=.5); shot('8_rows')
    e.tap(120,283); check('the row switches it off',until(lambda:acts()[-1]=='PowerStandby'))
    time.sleep(4); shot('9_off'); check('and it stays off',amp.power=='STANDBY' and acts()[-1]=='PowerStandby')
finally:
    open(f'{out}/{lang}.log','w').write(e.log()); e.close(); amp.stop(); shutil.rmtree(top,ignore_errors=True)
sys.exit(not ok)
