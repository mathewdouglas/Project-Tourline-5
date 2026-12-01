"""Bounded real WWS manager + channel/coherence runtime concurrency tests.
Synthetic queue data, actual lifted 23A8/3350/26B0/2798 routines. No transcript
substitution, native bodies, serial-address oracle, or game process.
"""
import pathlib,shutil,subprocess,tempfile,sys
ROOT=pathlib.Path(__file__).resolve().parents[2]; RT=ROOT/'scratch/runtime'
sys.path.insert(0,str(ROOT/'scripts/test'))
import native_w6_runtime as nrt, native_w6

MAIN=r'''
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "runtime/spu/spu_context.h"
#include "runtime/spu/spu_helpers.h"
#include "runtime/spu/spu_coherency.h"
#include "include/ps3emu/geotrace.h"
#include "include/ps3emu/framerec.h"
#include "include/ps3emu/chainrec.h"
''' + nrt.STUBS + r'''
void gt5p_chain_slot_claim(spu_context* c){(void)c;}
void gt5p_chain_body_start(spu_context* c){(void)c;}
void gt5p_chain_body_end(spu_context* c){(void)c;}
void gt5p_chain_job_done(spu_context* c){(void)c;}
void gt5p_chain_dep_dec(spu_context* c){(void)c;}
void gt5p_chain_dep_exit(spu_context* c){(void)c;}
void gt5p_chain_ready_store(spu_context* c){(void)c;}
extern void gt5p_wwsjob_spu_recomp_register(void);
extern void spu_begin_image(int);
extern void (*spu_lookup(uint32_t,int))(spu_context*);
extern void spu_mfc_release(spu_context*);
#define HD 0x01000000u
#define A  0x01001000u
#define B  0x01003000u
#define DEP 0x01006000u
#define END 0x3F000u
static spu_context cs[4];static volatile LONG bad,seen[1024],total;
static volatile LONG force_conflict,conflicts;
static __declspec(thread) int retire_phase,queue_commit,dep_commit;
static void be16(uint8_t* p,uint16_t v){p[0]=v>>8;p[1]=v;}
static void be32(uint8_t* p,uint32_t v){v=_byteswap_ulong(v);memcpy(p,&v,4);}
static uint16_t rd16(const uint8_t* p){return (uint16_t)(p[0]*256+p[1]);}
static uint32_t rd32(const uint8_t* p){uint32_t v;memcpy(&v,p,4);return _byteswap_ulong(v);}
static int run(spu_context* c,uint32_t entry,unsigned lr){
    c->pc=entry;c->gpr[lr]._u32[0]=END;c->host_depth=1;
    for(unsigned i=0;i<10000;i++){
        if(c->pc==END)return 1;
        void (*f)(spu_context*)=spu_lookup(c->pc,1);
        if(!f){printf("missing pc %X\n",c->pc);return 0;} f(c);
    }
    printf("bounded step limit pc %X\n",c->pc);return 0;
}
static void trace(void* ptr,int phase,uint32_t cmd,uint32_t ls,uint32_t ea,uint32_t size,uint32_t tag,uint32_t stat){
    (void)ptr;(void)ls;(void)size;(void)tag;
    if(phase && cmd==0xD0 && ea==HD && InterlockedCompareExchange(&force_conflict,0,1)==1){
        spu_lockline_lock();vm_base[HD+0x1c]^=1;spu_coh_notify_write(HD);spu_lockline_unlock();
        InterlockedIncrement(&conflicts);
    }
    if(retire_phase && phase && cmd==0xB4 && !stat){
        if(ea==HD)queue_commit++;
        if(ea==DEP){if(!queue_commit)InterlockedIncrement(&bad);dep_commit++;}
    }
}
static void reset(void){
    memset(vm_base+HD,0,0x10000);memset((void*)seen,0,sizeof seen);total=bad=0;
    uint8_t* h=vm_base+HD;
    be32(h,0x0182C400);be32(h+4,12032);be32(h+12,0xFFFFFFF0);
    be32(h+0x20,511);be32(h+0x24,511);be32(h+0x30,A);be32(h+0x34,B);
    for(unsigned q=0;q<4;q++)for(unsigned i=0;i<6;i++)be16(h+0x40+16*q+4+2*i,0xffff);
    for(unsigned i=0;i<4;i++){
        if(cs[i].ls){spu_coh_unregister(&cs[i]);spu_mfc_release(&cs[i]);}
        spu_context_init(&cs[i],i);cs[i].image_id=1;
        be32(cs[i].ls+0x1330,i);cs[i].gpr[1]._u32[0]=0x3ff00;
    }
}
static int claim(spu_context* c){
    c->gpr[3]._u32[0]=HD;c->gpr[4]._u32[0]=c->spu_id;
    return run(c,0x23A8,6);
}
static DWORD WINAPI worker(LPVOID ptr){
    spu_context* c=ptr;
    for(unsigned i=0;i<1024;i++){
        if(!claim(c)){InterlockedIncrement(&bad);break;}
        if((c->gpr[3]._u32[0]&65535)!=1)break;
        unsigned idx=(c->gpr[3]._u32[1]-0x02000000u)/128;
        if(idx>=400 || (c->gpr[4]._u32[0]&65535)!=idx || InterlockedIncrement(&seen[idx])!=1)InterlockedIncrement(&bad);
        InterlockedIncrement(&total);
    }
    return 0;
}
static int retire(spu_context* c,unsigned q,unsigned idx,unsigned remaining,unsigned dep){
    memset(c->ls+0x1440,0,96);be32(c->ls+0x12f0,0);
    be32(c->ls+0x1440,HD|q);be32(c->ls+0x1448,idx);
    if(dep){be32(c->ls+0x144c,1);be32(c->ls+0x1450,DEP);}
    if(remaining!=0xffff){be32(c->ls+0x1460,HD|q);be32(c->ls+0x1468,remaining);}
    queue_commit=dep_commit=0;retire_phase=1;
    int ok=run(c,0x3350,0);retire_phase=0;
    return ok && queue_commit==1 && dep_commit==(int)!!dep;
}
static DWORD WINAPI retiring(LPVOID p){spu_context* c=p;if(!retire(c,0,c->spu_id,0xffff,1))InterlockedIncrement(&bad);return 0;}
#define CHECK(x) do{if(!(x)){printf("FAIL line %d: %s\n",__LINE__,#x);return 1;}}while(0)
int main(void){
    _putenv("PS3_VERBOSE=0");
    vm_base=VirtualAlloc(NULL,0x100000000ull,MEM_RESERVE,PAGE_NOACCESS);CHECK(vm_base);
    CHECK(VirtualAlloc(vm_base+HD,0x10000,MEM_COMMIT,PAGE_READWRITE));
    for(unsigned p=HD>>16;p<((HD+0x10000)>>16);p++)g_vm_page_bitmap[p>>3]|=1u<<(p&7);
    spu_begin_image(1);gt5p_wwsjob_spu_recomp_register();g_ps3_mfc_trace=trace;
    reset();
    for(unsigned i=0;i<400;i++){be32(vm_base+A+8*i,0x00500001);be32(vm_base+A+8*i+4,0x02000000+128*i);}
    HANDLE th[4];for(unsigned i=0;i<4;i++)th[i]=CreateThread(NULL,0,worker,&cs[i],0,NULL);
    CHECK(WaitForMultipleObjects(4,th,TRUE,10000)==WAIT_OBJECT_0);
    for(unsigned i=0;i<4;i++)CloseHandle(th[i]);
    CHECK(!bad && total==400);for(unsigned i=0;i<400;i++)CHECK(seen[i]==1);
    printf("PASS actual GETLLAR/PUTLLC: 400 unique claims, four simultaneous manager contexts\n");
    // Type-2 barrier loads its halfword AT dependency pointer. +14 is the
    // SPU preferred-halfword alignment adjustment, not a structure offset.
    reset();be32(vm_base+A,2);be32(vm_base+A+4,DEP);be32(vm_base+A+8,0x00500001);be32(vm_base+A+12,0x02000000);
    be16(vm_base+DEP,1);be16(vm_base+DEP+14,0x7777);
    CHECK(claim(&cs[0]) && !(cs[0].gpr[3]._u32[0]&65535));
    CHECK(rd16(vm_base+HD+0x42)==0);
    be16(vm_base+DEP,0);CHECK(claim(&cs[0]) && (cs[0].gpr[3]._u32[0]&65535)==1);
    puts("PASS type-2 barrier: nonzero blocks cursor, zero permits subsequent job");
    // A real type-4 list switch at a 128-byte line boundary, then list reuse.
    reset();be16(vm_base+HD+0x40,15);be16(vm_base+HD+0x42,15);
    be32(vm_base+A+15*8,4);be32(vm_base+A+15*8+4,1);
    be32(vm_base+B,0x00500001);be32(vm_base+B+4,0x02000000);
    CHECK(claim(&cs[0]));
    if((cs[0].gpr[3]._u32[0]&65535)!=1)printf("switch result type=%X header q=%X epoch=%X word3=%X\n",cs[0].gpr[3]._u32[0],rd32(vm_base+HD+8),rd32(vm_base+HD+12),cs[0].gpr[3]._u32[3]);
    CHECK((cs[0].gpr[3]._u32[0]&65535)==1);
    CHECK(rd32(vm_base+HD+8)==1 && rd32(vm_base+HD+12)==0xffffffef);
    puts("PASS type-4 switch: queue/list generation changes at cache-line boundary");
    // Capacity boundary and two-list reuse, retaining each lane's persistent LS.
    reset();be16(vm_base+HD+0x40,510);be16(vm_base+HD+0x42,510);
    be32(vm_base+A+510*8,4);be32(vm_base+A+510*8+4,1);
    be32(vm_base+B,0x00500001);be32(vm_base+B+4,0x02000000);
    CHECK(claim(&cs[0]) && (cs[0].gpr[3]._u32[0]&65535)==1);
    CHECK(retire(&cs[0],1,0,0xffff,0));CHECK(rd16(vm_base+HD+0x54)==0xffff);
    memset(vm_base+A,0,4096);be32(vm_base+A,0x00500001);be32(vm_base+A+4,0x02000080);
    be16(vm_base+HD+0x40,0);be16(vm_base+HD+0x42,0); // producer recycles drained A
    be32(vm_base+B+8,4);be32(vm_base+B+12,0);
    CHECK(claim(&cs[0]));
    // First attempt may see its previously fetched empty cache entry. 250C
    // invalidates that cache; real 3020 performs a second claim after ready=0.
    CHECK(!(cs[0].gpr[3]._u32[0]&65535));CHECK(claim(&cs[0]));
    CHECK(cs[0].gpr[3]._u32[1]==0x02000080);
    CHECK(rd32(vm_base+HD+8)==0 && rd32(vm_base+HD+12)==0xffffffee);
    puts("PASS capacity boundary/list reuse: type4 twice, epoch decrement, persistent cache invalidation");
    // Retire one local slot while another same-queue slot remains, then drain.
    reset();be16(vm_base+HD+0x44,3);be16(vm_base+DEP,1);
    CHECK(retire(&cs[0],0,3,7,1));CHECK(rd16(vm_base+HD+0x44)==7 && rd16(vm_base+DEP)==0 && !bad);
    CHECK(retire(&cs[0],0,7,0xffff,0));CHECK(rd16(vm_base+HD+0x44)==0xffff);
    puts("PASS actual 3350 retirement: lowest local inflight marker, queue commit before dependency release");
    reset();be32(vm_base+A,0x00500001);be32(vm_base+A+4,0x02000000);
    force_conflict=1;CHECK(claim(&cs[0]) && conflicts==1 && (cs[0].gpr[3]._u32[0]&65535)==1);
    force_conflict=1;CHECK(retire(&cs[0],0,0,0xffff,0) && conflicts==2);
    puts("PASS injected reservation loss: actual claim/retirement retry without duplicate success");
    reset();be16(vm_base+DEP,4);
    for(unsigned i=0;i<4;i++){
        be32(vm_base+A+8*i,0x00500001);be32(vm_base+A+8*i+4,0x02000000+i*128);
    }
    for(unsigned i=0;i<4;i++)CHECK(claim(&cs[i]) && (cs[i].gpr[4]._u32[0]&65535)==i);
    for(unsigned i=0;i<4;i++)th[i]=CreateThread(NULL,0,retiring,&cs[i],0,NULL);
    CHECK(WaitForMultipleObjects(4,th,TRUE,10000)==WAIT_OBJECT_0);
    for(unsigned i=0;i<4;i++){CloseHandle(th[i]);CHECK(rd16(vm_base+HD+0x44+2*i)==0xffff);}
    CHECK(!bad && !rd16(vm_base+DEP));puts("PASS concurrent retirement: four lane markers drain, four dependency decrements exactly once");
    // Verified ABI profiling high word zero: attach/exit log cannot target queue.
    reset();uint8_t before[128];memcpy(before,vm_base+HD,128);
    for(unsigned i=0;i<4;i++){
        cs[i].gpr[4]._u32[0]=0;cs[i].gpr[4]._u32[1]=HD;
        CHECK(run(&cs[i],0x26B0,0));CHECK(run(&cs[i],0x2798,0));
    }
    CHECK(!memcmp(before,vm_base+HD,128));puts("PASS four-lane attach/exit profiling disabled: queue rows unchanged");
    for(unsigned i=0;i<4;i++){spu_coh_unregister(&cs[i]);spu_mfc_release(&cs[i]);}
    VirtualFree(vm_base,0,MEM_RELEASE);return 0;
}
'''

def main():
    with tempfile.TemporaryDirectory(prefix='w6-wws-') as d:
        d=pathlib.Path(d);(d/'main.c').write_text(MAIN)
        shutil.copytree(ROOT/'generated/spu_lifted/wwsjob',d/'wws',ignore=lambda _,ns:[x for x in ns if not x.endswith('.h')])
        src=(ROOT/'generated/spu_lifted/wwsjob/spu_recomp.c').read_text().replace('"../../runtime/spu/spu_helpers.h"','"spu_helpers.h"')
        (d/'wws/wws.c').write_text(src)
        jobs=[d/'wws/wws.c']+[RT/'runtime/spu'/f for f in ('spu_channels.c','spu_coherency.c','spu_drain.c','spu_interp.c')]+[d/'main.c']
        inc=' '.join(f'/I"{x}"' for x in (RT,RT/'include',RT/'runtime/spu',RT/'runtime/ppu'))
        lines=['@echo off',f'call "{native_w6.find_vs_vcvars()}" >nul 2>&1'];objs=[]
        for i,s in enumerate(jobs):
            o=d/f'{i}.obj';objs.append(f'"{o}"');lines.append(f'"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /O2 /MD /W0 /std:c17 /DSPU_CODEGEN_HELPERS /DSPU_LS_NO_PROBES /D_CRT_SECURE_NO_WARNINGS -msse4.1 {inc} /c "{s}" /Fo"{o}" || exit /b 1')
        lines.append(f'"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /MD {" ".join(objs)} /Fe"{d / "test.exe"}" || exit /b 1')
        (d/'b.cmd').write_text('\n'.join(lines));r=subprocess.run(['cmd','/c',str(d/'b.cmd')],capture_output=True,text=True)
        if r.returncode:print(r.stdout[-2000:],r.stderr[-2000:]);return r.returncode
        r=subprocess.run([str(d/'test.exe')],capture_output=True,text=True,timeout=30);print(r.stdout);print(r.stderr[-1800:] if r.returncode else '');return r.returncode
if __name__=='__main__':raise SystemExit(main())
