#!/usr/bin/env python3
"""One 60s run per installed game; optional comparison with the old-game run.
Serial owner only. Records all full PERF windows; no game/LED event filtering.
"""
import argparse
import json
from pathlib import Path
import re
import time
import api_test as a
from l_led_test import Device

def main():
    p=argparse.ArgumentParser();p.add_argument('--tag',required=True)
    p.add_argument('--compare');p.add_argument('--firmware-sha',required=True);args=p.parse_args()
    d=Device(args.tag);result={'firmware_sha':args.firmware_sha,'games':{}}
    old=json.loads(Path(args.compare).read_text()) if args.compare else None
    ok=True
    try:
        versions={x['id']:x['version'] for x in a.req('GET','/api/apps')[1]['apps']}
        for app in ('desk.dino','desk.plane'):
            d.send(':launch '+app,.5)
            check=a.status()['app']['state']=='running';ok &= check
            if old:
                initial=d.led();print('[LED] '+app+' ready '+str(initial),flush=True)
                check &= initial[:2]==('app','breathe')
            start=time.monotonic();next_key=start
            while time.monotonic()-start<60:
                if time.monotonic()>=next_key:
                    d.send('a',.01);next_key+=.45
                d.collect(.08)
            duration=time.monotonic()-start
            d.send('p',.2);d.send(':stop',.4)
            text=Path(d.log.name).read_text(errors='replace')
            rows=[(float(fps),int(window)) for fps,window in re.findall(r'\[PERF\] '+re.escape(app)+r' fps=([0-9.]+).*?window_ms=(\d+)',text)]
            segment=text.rsplit('[RT] start '+app+' ',1)[-1].split('[RT] stop '+app+' ',1)[0]
            sequence=list(map(int,re.findall(r'\[PF\] (\d+)',segment)))
            complete=bool(sequence) and all(b==a+1 for a,b in zip(sequence,sequence[1:]))
            fps=[f for f,w in rows if w>=4500]
            data={'version':versions[app],'duration_s':duration,'fps':fps,
                  'capture_complete':complete,'sequence':sequence,'mean':sum(fps)/len(fps) if fps else 0,'min':min(fps) if fps else 0}
            passed=check and complete and duration>=60 and len(fps)>=10 and data['min']>=25
            if old:
                data['drop']=old['games'][app]['mean']-data['mean']
                passed &= data['drop']<=1
            data['passed']=passed;ok &= passed;result['games'][app]=data
            print('[%s] %s %s'%('PASS' if passed else 'FAIL',app,json.dumps(data)),flush=True)
    finally:
        d.send(':stop',.2);d.clock();d.close()
        result['passed']=bool(ok)
        Path('Desk/logs/'+args.tag+'_result.json').write_text(json.dumps(result,indent=2))
    return 0 if ok else 1
if __name__=='__main__':raise SystemExit(main())
