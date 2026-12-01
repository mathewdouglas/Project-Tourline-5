"""Exercise the actual private recorder, overflow, close while callbacks run,
LS/register non-mutation, checked patch sites and conservative binary reader.
No game process or fixture is required.
"""
import importlib.util
import pathlib
import subprocess
import tempfile

ROOT=pathlib.Path(__file__).resolve().parents[2]
spec=importlib.util.spec_from_file_location('sched', ROOT/'scripts/diag/w6_sched.py')
s=importlib.util.module_from_spec(spec); spec.loader.exec_module(s)

HARNESS=r'''
#include <thread>
#include <vector>
#include "PROBE"
int main() {
    if (w6sched_on || rows) return 1;
    uint32_t p[56]={123}; w6sched_emit('X',p,56);
    if (used || active) return 2; // default off touches no buffer
    rows=(Record*)calloc(cap,sizeof(Record));
    auto* c=new spu_context{}; c->ls=c->ls_store;
    c->ls[0x1333]=2;
    auto* before=new spu_context(*c);
    w6sched_lane(0x4ffc2000,64,2);
    InterlockedExchange(&w6sched_on,1);
    w6sched_manager(c,0x250c);
    if (memcmp(c,before,sizeof(*c)) || used!=1 || rows[0].p[4]!=2 || rows[0].p[1]!=64) return 3;
    used=cap; w6sched_emit('X',p,56);
    if (dropped!=1 || used!=cap+1) return 4;
    used=0; dropped=0;
    std::vector<std::thread> ts;
    std::atomic<bool> stop{false};
    for(int j=0;j<4;j++) ts.emplace_back([&]{while(!stop) w6sched_emit('X',p,56);});
    while(used<1000) SwitchToThread();
    InterlockedExchange(&w6sched_on,0);
    while(active.load(std::memory_order_seq_cst)) SwitchToThread();
    auto n=used.load(); Sleep(5);
    if(used!=n) return 5; // late callbacks cannot reserve/write after close
    stop=true; for(auto& t:ts)t.join();
    for(unsigned j=0;j<n && j<cap;j++)
        if(rows[j].kind!='X' || rows[j].seq!=j || rows[j].n!=56 || rows[j].p[0]!=123) return 6;
    puts("PASS actual recorder: default off, LS/GPR unchanged, overflow, concurrent close and late callbacks");
}
'''
def main():
    s.host_source((s.RT/'libs/spurs/cellSpurs.c').read_text())
    s.manager_source((ROOT/'generated/spu_lifted/wwsjob/spu_recomp.c').read_text())
    try: s.host_source('invalid source')
    except AssertionError: pass
    else: raise AssertionError('patch did not fail closed')
    def row(k,q,p): return dict(k=k,q=q,p=p,seq=q,tid=1)
    p=[0]*32; p[0:2]=[0x4ffc2000,64]; p[4]=4; p[5]=255
    p[9:14]=[4,8,5,0x07070707,0x07070000];p[18]=1
    p[6]=p[23]=2; p[7]=p[24]=1; p[22]=64;p[25]=8;p[26]=4
    dec=[0]*56;dec[:6]=[p[0],64,0,0x2460,0,0x019e1700]; dec[38]=0x00500001
    claim=dec.copy();claim[3]=0x24b8
    rr=[row('D',1,p),row('N',2,p),row('M',3,dec),row('M',4,claim),row('E',5,p)]
    key='claims_after_refused_join_with_excluded_eligible_lanes'
    assert s.causal_summary(rr,10_000_000)['causal_counts'][key]==1
    assert not s.causal_summary(rr[:-1],10_000_000)['causal_counts'].get(key)
    assert not s.causal_summary([rr[0],rr[2],row('N',3.5,p),rr[3],rr[4]],10_000_000)['causal_counts'].get(key)
    assert not s.causal_summary([x for x in rr if x['k']!='N'],10_000_000)['causal_counts'].get(key)
    print('PASS correlator: complete pass + rejected join + subsequent decision + committed claim required')
    with tempfile.TemporaryDirectory(prefix='w6sched-test-') as d:
        d=pathlib.Path(d); cpp=d/'test.cpp'; exe=d/'test.exe'
        cpp.write_text(HARNESS.replace('PROBE',(ROOT/'scripts/diag/w6_sched_probe.cpp').as_posix()))
        cmd=[s.CLANG,'/nologo','/O2','/MD','/EHsc','/std:c++17','/D_CRT_SECURE_NO_WARNINGS',
             '/I'+str(s.RT/'runtime/spu'),'/I'+str(s.RT/'include'),str(cpp),'/Fo'+str(d/'test.obj'),'/Fe'+str(exe)]
        subprocess.run(cmd,check=True,capture_output=True,text=True)
        for _ in range(3): subprocess.run([str(exe)],check=True)
    print('PASS checked hook sites; no production source edited')

if __name__=='__main__': main()
