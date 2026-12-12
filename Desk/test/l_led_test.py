#!/usr/bin/env python3
"""LED toolkit E2. Serial keys/:led; HTTP status confirms screen. No reset.
DESK_HOST=192.168.0.104 python Desk/test/l_led_test.py --tag UNIQUE
"""
import argparse
import hashlib
import http.client
import json
import threading
import os
from pathlib import Path
import re
import struct
import sys
import time
import serial
import api_test as a
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'SelfTest/tools'))
import serial_screenshot as shot

results=[]
def check(name,ok,detail=''):
    results.append(bool(ok)); print('[%s] %s %s' % ('PASS' if ok else 'FAIL', name, detail),flush=True)

class Device:
    def __init__(self,tag):
        self.s=shot.open_port('/dev/cu.usbmodem21201')
        self.s.timeout=.01
        self.log=Path('Desk/logs/led_'+tag+'.log').open('xb',buffering=0)
    def collect(self,seconds):
        end=time.monotonic()+seconds; data=b''
        while time.monotonic()<end:
            b=self.s.read(4096)
            self.log.write(b); data+=b
        return data
    def send(self,cmd,wait=.15):
        self.log.write(('[host] '+cmd+'\n').encode())
        self.s.write((cmd+'\n').encode()); return self.collect(wait)
    def led(self):
        data=self.send(':led',.08)
        deadline=time.monotonic()+.6
        while b'[LED] top=' not in data and time.monotonic()<deadline:
            data+=self.collect(.03)
        m=re.search(rb'top=(\w+) fx=(\w+) out=([0-9A-F ]+)',data)
        if not m: raise RuntimeError('missing :led response '+repr(data))
        colors=[bytes.fromhex(c.decode()) for c in m[3].split()]
        return m[1].decode(),m[2].decode(),colors
    def clock(self):
        self.send(':home',.2)
        for _ in range(7):
            r=self.led()
            if r[0:2]==('system','marker') and r[2][0]!=bytes(3): return
            self.send('b',.25)
        raise RuntimeError('cannot select CLOCK')
    def screenshot(self,path):
        self.s.write(b's')
        _,rest=shot.read_until(self.s,b'[SHOT] ',time.time()+4)
        while b'\n' not in rest: rest+=self.s.read(4096)
        header,data=rest.split(b'\n',1)
        w,h,fmt,n=header.split()[:4];w,h,n=int(w),int(h),int(n)
        assert fmt==b'RGB565LE'
        end=time.time()+4
        while len(data)<n and time.time()<end: data+=self.s.read(n-len(data))
        assert len(data)>=n
        rows=[]
        for y in range(h):
            row=[]
            for x in range(w):
                v=struct.unpack_from('<H',data,2*(y*w+x))[0]
                r,g,b=(v>>11)&31,(v>>5)&63,v&31
                row.extend(((r<<3)|(r>>2),(g<<2)|(g>>4),(b<<3)|(b>>2)))
            rows.append(row)
        Path(path).write_bytes(shot.png_bytes(w,h,rows))
        print('[SHOT] '+path,flush=True)
    def close(self):
        self.s.close();self.log.close()

def lit(r): return sum(c!=bytes(3) for c in r[2])

def l2a(d,tag):
    d.clock()
    for i,slot in enumerate([0,1,3,4,5,7,0]):
        if i:d.send('b',.25)
        r=d.led()
        check('home slot '+str(slot),r[:2]==('system','marker') and [j for j,c in enumerate(r[2]) if c!=bytes(3)]==[slot],str(r))
    d.send('D',.4);r=d.led();check('home B hold has no feedback',r[0]=='system',str(r));d.send('U',.2)
    d.clock();d.send('a',.3)
    check('clock screen',a.status()['screen']=='clock')
    d.send('D',.38);r=d.led()
    check('system B partial progress',r[:2]==('feedback','progress') and 0<lit(r)<8,str(r))
    d.send('U',.1);r=d.led();check('early release restores system',r[0]=='system',str(r))
    d.clock();d.send('a',.3) # early B release is a click and opens Clock's Settings
    d.send('B',.64);r=d.led();check('system long confirmation flash',r[:2]==('feedback','flash'),str(r))
    d.collect(1);check('clock B long back',a.status()['screen']=='launcher')
    d.clock();d.send('b',.25);d.send('b',.25);d.send('a',.3)
    check('games list',a.status()['screen']=='applist')
    first=d.led();d.send('b',.25);second=d.led()
    check('list marker follows selection',first[1]=='marker' and second[1]=='marker' and first[2]!=second[2],str((first,second)))
    d.send(':launch desk.dino',.5)
    check('dino foreground',a.status()['screen']=='app')
    d.send('D',.55);r=d.led()
    check('app B partial progress',r[:2]==('feedback','progress') and 0<lit(r)<8,str(r))
    d.screenshot('Desk/docs/device/'+tag+'_app_hold.png')
    d.send('U',.1);r=d.led();check('app early release restores APP',r[0]=='app',str(r))
    assert a.req('POST','/api/settings',{'led_max':0})[0]==200
    d.collect(.2);d.send('D',.5);r=d.led()
    check('LED disabled output black',all(c==bytes(3) for c in r[2]),str(r))
    d.screenshot('Desk/docs/device/'+tag+'_app_hold_led_off.png')
    d.send('U',.1)
    assert a.req('POST','/api/settings',{'led_max':255})[0]==200
    d.send(':stop',.3)
    d.clock();d.send('b',.25);d.send('a',.3)
    check('timer screen',a.status()['screen']=='timer')
    a.req('POST','/api/timer?action=countdown');d.collect(.2)
    d.send('a',.3);r1=d.led();d.collect(4.3);r2=d.led()
    check('timer progress decreases',r1[:2]==r2[:2]==('system','progress') and lit(r2)<lit(r1),str((r1,r2)))
    d.send('a',.2);r=d.led();check('paused timer dim progress',r[:2]==('system','progress') and max(max(c) for c in r[2])<=18,str(r))
    assert a.req('POST','/api/settings',{'countdown_s':100})[0]==200
    d.collect(.3);same=d.led()
    check('paused settings edit preserves current fraction',same[2]==r[2],str(same))
    # A software reset is a separate scenario: close serial before API reset,
    # then reopen without resetting and navigate back to TIMER.
    d.s.close()
    assert a.req('POST','/api/reboot')[0]==200
    time.sleep(2)
    d.s=shot.open_port('/dev/cu.usbmodem21201');d.s.timeout=.01
    d.collect(.3);d.clock();d.send('b',.2);d.send('a',.3)
    restored=d.led()
    check('paused fraction survives settings edit and soft reset',restored[:2]==('system','progress') and restored[2]==r[2],str(restored))
    a.req('POST','/api/timer?action=cancel');d.collect(.3);r=d.led()
    check('cancel restores timer marker',r[:2]==('system','marker'),str(r))
    d.clock()

def l2b(d, tag, only_foreground=False):
    import mapk
    app_id = 'test.ledinstall'
    def package(version, corrupt=False):
        src = b'function draw() gfx.clear(0) end\n--' + b'padding '*256
        manifest = {'id':app_id, 'name':'LED install', 'version':version, 'api':1,
                    'files':[{'path':'main.lua','size':len(src),'sha256':hashlib.sha256(src).hexdigest()}]}
        data=bytearray(mapk.assemble(manifest,[src]))
        if corrupt: data[-1] ^= 1
        return bytes(data)
    def install(data, foreground=False, bad=False):
        reply=[]
        def upload():
            try:
                conn=http.client.HTTPConnection(a.HOST,timeout=20)
                conn.putrequest('POST','/api/apps/install')
                conn.putheader('X-Desk-Token',a.TOKEN)
                conn.putheader('Content-Type','application/octet-stream')
                conn.putheader('Content-Length',str(len(data)));conn.endheaders()
                for off in range(0,len(data),128):
                    conn.send(data[off:off+128]);time.sleep(.07)
                response=conn.getresponse();reply.append((response.status,response.read()));conn.close()
            except Exception as e: reply.append(('exception',str(e)))
        worker=threading.Thread(target=upload);worker.start()
        rows=[];deadline=time.monotonic()+25
        while (worker.is_alive() or not reply) and time.monotonic()<deadline:
            rows.append(d.led());d.collect(.02)
        worker.join(1)
        for _ in range(7): rows.append(d.led());d.collect(.02)
        print('[INSTALL] '+str(reply),flush=True)
        check('negative install rejected' if bad else 'install accepted',bool(reply) and reply[0][0]==(400 if bad else 200),str(reply))
        if foreground:
            check('install does not override APP',all(r[0]=='app' for r in rows),str([(r[0],r[1]) for r in rows]))
            check('foreground result logged, not flashed',b'(app foreground, not shown)' in Path(d.log.name).read_bytes())
        else:
            check('install busy/progress visible',any(r[0]=='system' and r[1] in ('busy','progress') for r in rows),str([(r[0],r[1]) for r in rows]))
            want=bytes((90,0,0) if bad else (0,90,21))
            check('failed result flash' if bad else 'successful result flash',any(r[:2]==('feedback','flash') and want in r[2] for r in rows))
    if any(x['id']==app_id for x in a.req('GET','/api/apps')[1]['apps']):
        raise RuntimeError('LED install fixture already exists; refusing to overwrite')
    try:
        d.clock()
        if not only_foreground:
            install(package('1.0.0'))
            install(package('1.0.1',True),bad=True)
        d.send(':launch desk.dino',.4)
        install(package('1.0.1'),foreground=True)
    finally:
        d.send(':stop',.3);a.uninstall(app_id);d.clock()


def l3a(d, tag):
    app_id='test.ledfx'
    if any(x['id']==app_id for x in a.req('GET','/api/apps')[1]['apps']):
        raise RuntimeError('LED FX fixture already exists')
    try:
        code,_,_=a.install(a.build('ledfx'));check('API 2 fixture installed',code==200,str(code))
        d.send(':launch '+app_id,.7)
        r=d.led();check('API2 progress',r[:2]==('app','progress') and lit(r)==4,str(r))
        for name in ('busy','breathe'):
            d.send('a',.15);r=d.led();check('API2 '+name,r[:2]==('app',name),str(r))
        d.send('a',.025);r=d.led();check('API2 flash green',r[:2]==('app','flash') and bytes((0,255,60)) in r[2],str(r))
        d.collect(.3);r=d.led();check('flash preserves breathe base',r[:2]==('app','breathe'),str(r))
        d.collect(.8);d.send('a',.025);r=d.led()
        check('API2 flash red',r[:2]==('app','flash') and bytes((255,0,0)) in r[2],str(r))
        d.collect(.55);d.send('a',.15);r=d.led()
        check('API2 stop restores retained raw',r[:2]==('app','raw') and r[2]==[bytes((10,20,30))]*8,str(r))
        d.send('a',.15);r=d.led();check('API2 clear',r[:2]==('app','raw') and not lit(r),str(r))
    finally:
        d.send(':stop',.2);a.uninstall(app_id);d.clock()


def main():
    p=argparse.ArgumentParser();p.add_argument('--tag',default=time.strftime('%Y%m%d_%H%M%S'));p.add_argument('--part',choices=['l2a','l2b','l2b-foreground','l3a','all'],default='all');args=p.parse_args()
    orig=a.req('GET','/api/settings')[1];orig=orig.get('settings',orig)
    st=a.status()
    if st['app']['id'] or st['timer']['state']!='idle':raise RuntimeError('requires idle device')
    d=Device(args.tag)
    try:
        assert a.req('POST','/api/settings',{'dim_after_s':0,'led_max':255,'countdown_s':10})[0]==200
        d.collect(.3)
        if args.part in ('l2a','all'): l2a(d,args.tag)
        if args.part in ('l2b','all'): l2b(d,args.tag)
        if args.part=='l2b-foreground': l2b(d,args.tag,only_foreground=True)
        if args.part in ('l3a','all'): l3a(d,args.tag)
    finally:
        d.send('U',.1);d.send(':stop',.2)
        a.req('POST','/api/timer?action=cancel')
        a.req('POST','/api/settings',{k:orig[k] for k in ('dim_after_s','led_max','countdown_s')})
        d.clock();d.close()
    check('restored idle/home',a.status()['screen']=='launcher' and a.status()['timer']['state']=='idle')
    print('[LED] END passed=%d expected=%d'%(sum(results),len(results)),flush=True)
    return 0 if all(results) else 1
if __name__=='__main__':sys.exit(main())
