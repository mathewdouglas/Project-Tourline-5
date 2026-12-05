"""Live-clock alignment refusals plus real read-only sampler smoke on this process."""
import copy
import csv
import ctypes
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'diag'))
from cwake_live import clock_metrics

rows=[dict(qpc=str(i*1000),qpc_freq='1000000',cpu_100ns=str(i*70000),
           unix_ms=str(1700000000000+i),**{'421850BC':str(i)}) for i in range(0,34001,50)]
frames=[[1700000000000+i,1,1] for i in range(0,34001,20)]
result=clock_metrics(rows,frames)
assert result['primary']['clock_wall']==1 and result['primary']['cpu_per_sim_s']==7
assert result['primary']['fps']==50 and len(result['segments'])==3
checks=1

def refused(change,reason):
    global checks
    changed=copy.deepcopy(rows);change(changed)
    try:clock_metrics(changed,frames)
    except ValueError as e:assert reason in str(e),str(e)
    else:raise AssertionError('Invalid clock accepted')
    checks+=1

refused(lambda x:x.__delitem__(slice(0,60)), 'onset')
refused(lambda x:x.__delitem__(slice(630,None)), 'covered')
refused(lambda x:x[100].update({'421850BC':'0'}),'reset')
refused(lambda x:x[100].update(cpu_100ns='0'),'CPU')
refused(lambda x:x[100].update(qpc='0'),'QPC')
refused(lambda x:x[100].update(qpc_freq='9999'),'frequency')
refused(lambda x:x[100].update(unix_ms='nan'),'UTC')
refused(lambda x:x.__delitem__(slice(100,110)),'sampling gap')
# A loading value before the observed race reset is outside the armed trace.
prefixed=copy.deepcopy(rows)
prefix=[]
for i in range(10):
    r=copy.deepcopy(rows[0]);r.update(qpc=str(-500000+i*50000),unix_ms=str(1700000000000-500+i*50),
                                   cpu_100ns=str(-35000000+i*3500000),**{'421850BC':str(4600+i*50)})
    prefix.append(r)
result=clock_metrics(prefix+prefixed,frames)
assert result['pre_zero_rows']==10 and result['primary']['clock_wall']==1
checks+=1

if len(sys.argv)>1:
    tool=Path(sys.argv[1]).resolve()
    word=ctypes.c_uint32(0);stop=threading.Event()
    def update():
        t0=time.perf_counter()
        while not stop.is_set():
            ms=1000+int((time.perf_counter()-t0)*1000)
            word.value=int.from_bytes(ms.to_bytes(4,'big'),'little')
            stop.wait(.01)
    thread=threading.Thread(target=update);thread.start()
    try:
        with tempfile.TemporaryDirectory(prefix='gt5-live-clock-') as folder:
            output=Path(folder)/'clock.csv'
            args=[str(tool),'rec-quiet',str(os.getpid()),f'{ctypes.addressof(word):X}','0',str(output),'3']
            run=subprocess.run(args,capture_output=True,text=True,timeout=10)
            assert run.returncode==0,run.stdout+run.stderr
            captured=list(csv.DictReader(output.open()))
            values=[int(r['00000000']) for r in captured]
            assert len(values)>30 and values[-1]-values[0]>2000 and all(b>=a for a,b in zip(values,values[1:]))
            checks+=1
            # Finish on the guest clock, while the target process is still alive.
            stop_at=int.from_bytes(word.value.to_bytes(4,'little'),'big')+500
            before=time.perf_counter()
            run=subprocess.run(args+[str(stop_at)],capture_output=True,text=True,timeout=10)
            assert run.returncode==0 and time.perf_counter()-before<2
            captured=list(csv.DictReader(output.open()))
            assert int(captured[-1]['00000000'])>=stop_at
            checks+=1
            # A failed memory read cannot become a plausible zero clock.
            args[3]='0'
            run=subprocess.run(args,capture_output=True,text=True,timeout=10)
            assert run.returncode==3 and 'clock read failed' in run.stderr
            checks+=1
    finally:
        stop.set();thread.join()

print(f'PASS: {checks} live-clock alignment/sampler checks')
