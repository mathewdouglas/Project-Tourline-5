"""Compile ACTUAL runtime dispatch/join/end + production W6 header in isolation.
Only external OS event delivery, guest memory and unrelated diagnostics are stubbed.
Deterministic races use the real SRW lock/Interlocked operations, never a model.
"""
import pathlib,re,subprocess,tempfile,sys
ROOT=pathlib.Path(__file__).resolve().parents[2]
RT=ROOT/'scratch/runtime'
sys.path.insert(0,str(ROOT/'scripts/test')); import native_w6

def function(s,name):
    m=re.search(r'^static (?:int|void) '+name+r'\([^;]*?\)\n\{',s,re.M);assert m,name
    begin=m.start(); i=m.end(); depth=1
    # These routines contain no brace characters in string literals.
    while depth:
        depth += (s[i]=='{')-(s[i]=='}');i+=1
    return s[begin:i]

PREFIX=r'''
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8; typedef uint32_t u32; typedef uint64_t u64;
typedef void (*spu_lifted_entry_fn)(void*);
#define CELL_SPURS_MAX_WORKLOAD 16
#define CELL_SPURS_MAX_SPU 8
static u8* vm_base;
static u32 vm_read32(u32 p) { u32 v;memcpy(&v,vm_base+p,4);return _byteswap_ulong(v); }
static u64 vm_read64(u32 p) { u64 v;memcpy(&v,vm_base+p,8);return _byteswap_uint64(v); }
static void put32(u32 p,u32 v) {v=_byteswap_ulong(v);memcpy(vm_base+p,&v,4);}
static void put64(u32 p,u64 v) {v=_byteswap_uint64(v);memcpy(vm_base+p,&v,8);}
#define PS3_FREC(...) ((void)0)
#define PS3_CHAINREC(...) ((void)0)
#define ps3_tl(...) ((void)0)
#define spurs_kev(...) ((void)0)
'''

STUBS=r'''
static volatile LONG ends,wakes[8],pending[8],bad;
static int fail_event=-1;
static BOOL test_event(HANDLE h) {
    unsigned i=(unsigned)(uintptr_t)h-1;
    struct spurs_wkl_group* g=&s_wkl_group[6];
    if(i>=8 || g->lane_run[i]!=1 || g->w6_lane_gen[i]!=g->dispatch_n) {InterlockedIncrement(&bad);return FALSE;}
    if((int)i==fail_event) return FALSE;
    if(InterlockedExchange(&pending[i],1)) InterlockedIncrement(&bad);
    InterlockedIncrement(&wakes[i]);return TRUE;
}
#define SetEvent test_event
static int spurs_kern_wake_on(void) {return 1;}
static void spurs_kern_wake(u32 ea) {(void)ea;InterlockedIncrement(&ends);}
static void spurs_cont_store(u32 a,u32 b,u8 c) {(void)a;(void)b;(void)c;}
static void spurs_flag_pending_restore(struct spurs_wkl_group* g) {(void)g;}
static int spurs_lane_kick_wake_on(void) {return 0;}
static struct { struct spurs_wkl_group* g; int i; } s_pool_slot[16][8];
static DWORD WINAPI spurs_pool_lane(LPVOID p) {(void)p;abort();return 0;}
static volatile LONG64 s_pass_us[16]; static volatile LONG s_pass_n[16];
static void spurs_group_end(struct spurs_wkl_group* g);
'''

MAIN=r'''
#define CHECK(x) do {if(!(x)){printf("FAIL line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static void setup(struct spurs_wkl_group* g) {
    memset(g,0,sizeof(*g)); InitializeSRWLock(&g->join_lock);
    memset((void*)wakes,0,sizeof wakes);memset((void*)pending,0,sizeof pending);ends=bad=0;fail_event=-1;
    g->a.ea=0x4ffc2000;g->a.wid=6;g->a.arg=0x019e1700;g->a.pm=vm_base+0x0182c400;
    g->a.pm_size=12032;g->a.image_id=1;g->lanes=4;g->busy=1;g->dispatch_n=99;
    SpursWorkload* w=&s_workloads[6];memset(w,0,sizeof(*w));w->in_use=1;w->spurs_ea=g->a.ea;
    w->pm=(void*)(uintptr_t)0x0182c400;w->sizePm=12032;w->data=g->a.arg;
    put64(g->a.ea+SPURS_WKL_INFO1+6*32,0x0182c400);
    put64(g->a.ea+SPURS_WKL_INFO1+6*32+8,g->a.arg);
    put32(g->a.ea+SPURS_WKL_INFO1+6*32+16,12032);
    for(unsigned i=0;i<8;i++) {
        g->lane_go[i]=(HANDLE)(uintptr_t)(i+1);g->idle_streak[i]=20;
        g->lane_a[i].arg=0xdeadbeef;g->w6_lane_gen[i]=1;
        w->priority[i]=i<6?7:0;vm_base[g->a.ea+SPURS_WKL_INFO1+6*32+24+i]=w->priority[i];
    }
    vm_base[g->a.ea+SPURS_WKL_MAXCONT+6]=4;vm_base[g->a.ea+SPURS_WKL_READY1+6]=8;
    vm_base[g->a.ea+SPURS_NSPUS]=5;vm_base[0x019e172f]=0;
}
static int finish(struct spurs_wkl_group* g,unsigned i) {
    if(!g->lane_run[i] || !pending[i]) return 0;
    pending[i]=0;spurs_pool_return(g,i);return 1;
}
static DWORD WINAPI notifier(LPVOID p) {
    u64 token=*(u64*)p;
    for(unsigned i=0;i<1000;i++) spurs_w6_notify(token,8);
    return 0;
}
static DWORD WINAPI returner(LPVOID p) {finish(p,0);return 0;}
static DWORD WINAPI consumer(LPVOID p) {spurs_w6_consume(p);return 0;}
static DWORD WINAPI configurer(LPVOID p) {cellSpurs_w6_reentry_configure((int)(uintptr_t)p);return 0;}
/* Budgets 0 and 1 (and what a bad value means), on the same production routines. */
static int budget_main(struct spurs_wkl_group* g,int want) {
    CHECK(s_w6_max_extra==want);
    while(g->busy) CHECK(finish(g,0));
    setup(g);CHECK(spurs_pool_dispatch(g));u64 t=spurs_w6_capture(g->a.ea,6);
    spurs_w6_notify(t,8);spurs_w6_notify(t,8);                 /* repeated notices coalesce */
    CHECK(spurs_w6_consume(g)==want && g->remaining==1+want && g->w6_burst==1);
    CHECK(!!g->lane_in[1]==want && !g->lane_in[2] && !g->lane_in[3] && wakes[2]==0 && wakes[3]==0);
    spurs_w6_notify(t,8);CHECK(!spurs_w6_consume(g));          /* one burst: the budget is not refilled */
    CHECK(g->remaining==1+want);
    if(want) CHECK(finish(g,1));
    spurs_w6_notify(t,8);CHECK(!spurs_w6_consume(g));          /* nor by a lane that came back */
    if(want) { spurs_group_join_locked(g,8);CHECK(g->lane_run[1] && !g->lane_run[2] && !g->lane_run[3]); /* a join re-takes only lanes of the pass */
               CHECK(finish(g,1)); }
    CHECK(finish(g,0) && ends==1 && !g->remaining && !g->w6_token && !bad);
    spurs_w6_notify(t,8);CHECK(!g->w6_token);                  /* stale notice after the end */
    g->busy=1;CHECK(spurs_pool_dispatch(g));spurs_w6_notify(t,8);CHECK(!spurs_w6_consume(g)); /* and in the next pass */
    t=spurs_w6_capture(g->a.ea,6);spurs_w6_notify(t,8);CHECK(spurs_w6_consume(g)==want);      /* which has its own budget */
    for(unsigned i=0;i<4;i++) if(g->lane_run[i]) CHECK(finish(g,i));
    CHECK(ends==2 && !g->remaining && !bad);
    /* a wake that fails, and a lane already running, do not use the budget */
    setup(g);CHECK(spurs_pool_dispatch(g));fail_event=1;spurs_w6_notify(spurs_w6_capture(g->a.ea,6),8);
    CHECK(spurs_w6_consume(g)==want && !g->lane_in[1] && !g->lane_run[1] && !!g->lane_in[2]==want && g->remaining==1+want);
    for(unsigned i=0;i<4;i++) if(g->lane_run[i]) CHECK(finish(g,i));
    CHECK(ends==1 && !g->remaining && !bad);
    setup(g);CHECK(spurs_pool_dispatch(g));g->lane_run[1]=1;g->remaining++;pending[1]=wakes[1]=1;
    spurs_w6_notify(spurs_w6_capture(g->a.ea,6),8);
    CHECK(spurs_w6_consume(g)==want && wakes[1]==1 && g->remaining==2+want && !!g->lane_in[2]==want && !g->lane_in[3]);
    for(unsigned i=0;i<4;i++) if(g->lane_run[i]) CHECK(finish(g,i));
    CHECK(ends==1 && !g->remaining && !bad);
    /* live reductions still win over the budget */
    for(unsigned which=0;which<4;which++) {
        setup(g);CHECK(spurs_pool_dispatch(g));
        if(which==0) vm_base[g->a.ea+SPURS_WKL_MAXCONT+6]=1;
        if(which==1) vm_base[g->a.ea+SPURS_NSPUS]=1;
        if(which==2) vm_base[g->a.ea+SPURS_WKL_READY1+6]=1;
        if(which==3) for(unsigned i=1;i<4;i++) vm_base[g->a.ea+SPURS_WKL_INFO1+6*32+24+i]=0;
        spurs_w6_notify(spurs_w6_capture(g->a.ea,6),8);CHECK(!spurs_w6_consume(g) && g->remaining==1);
        CHECK(finish(g,0) && ends==1 && !bad);
    }
    for(unsigned k=0;k<300;k++) {
        setup(g);CHECK(spurs_pool_dispatch(g));u64 n=spurs_w6_capture(g->a.ea,6);
        HANDLE hs[3]={CreateThread(NULL,0,notifier,&n,0,NULL),CreateThread(NULL,0,returner,g,0,NULL),CreateThread(NULL,0,consumer,g,0,NULL)};
        WaitForMultipleObjects(3,hs,TRUE,INFINITE);for(unsigned i=0;i<3;i++) CloseHandle(hs[i]);
        unsigned in=0;for(unsigned i=1;i<4;i++) { in+=g->lane_in[i]; if(g->lane_run[i]) CHECK(finish(g,i)); }
        CHECK((int)in<=want && !g->remaining && !g->busy && ends==1 && !g->w6_token && !bad);
    }
    printf("PASS budget %d: one burst, coalesced and stale notices, failed wake and CAS, live limits, joins, 300 last-return races\n",want);
    return 0;
}
int main(int argc,char** argv) {
    const int on=argc>1 && !strcmp(argv[1],"on");
    const int rollback=argc>1 && !strcmp(argv[1],"rollback");
    const int cohrollback=argc>1 && !strcmp(argv[1],"cohrollback");
    _putenv(cohrollback?"SPURS_CONT_COH=0":"SPURS_CONT_COH=1");
    _putenv(rollback?"GT5P_W6_REENTER=0":"GT5P_W6_REENTER=1");
    /* the budget is read once, with the switch: one process per value */
    if(argc>2) { char e[64];snprintf(e,sizeof e,"GT5P_W6_REENTER_MAX_EXTRA=%s",argv[2]);_putenv(e); }
    HANDLE cfg[8];for(unsigned i=0;i<8;i++) cfg[i]=CreateThread(NULL,0,configurer,(void*)(uintptr_t)(on||rollback||cohrollback),0,NULL);
    WaitForMultipleObjects(8,cfg,TRUE,INFINITE);for(unsigned i=0;i<8;i++)CloseHandle(cfg[i]);
    vm_base=VirtualAlloc(NULL,0x100000000ull,MEM_RESERVE,PAGE_NOACCESS);CHECK(vm_base);
    CHECK(VirtualAlloc(vm_base+0x4ffc0000,0x10000,MEM_COMMIT,PAGE_READWRITE));
    CHECK(VirtualAlloc(vm_base+0x019e0000,0x10000,MEM_COMMIT,PAGE_READWRITE));
    struct spurs_wkl_group* g=&s_wkl_group[6];setup(g);CHECK(spurs_pool_dispatch(g));
    CHECK(g->remaining==1 && g->lane_in[0] && !g->lane_in[1]);
    if(!on) {
        CHECK(!g->w6_token && g->lane_a[1].arg==0xdeadbeef);
        spurs_w6_notify(spurs_w6_capture(g->a.ea,6),8);CHECK(!spurs_w6_consume(g));
        CHECK(finish(g,0) && ends==1 && !g->busy && !bad);
        puts("PASS disabled/wrong target: original selection/args/wakes retained");return 0;
    }
    if(argc>2) { if(atoi(argv[3])<3) return budget_main(g,atoi(argv[3])); CHECK(s_w6_max_extra==atoi(argv[3])); }
    for(unsigned i=0;i<4;i++) CHECK(g->lane_a[i].arg==g->a.arg && g->lane_a[i].spu_num==i &&
        g->w6_lane_gen[i]==g->dispatch_n && g->lane_a[i].did_work==&g->lane_work[i]);
    CHECK(!spurs_w6_capture(g->a.ea,5));CHECK(!spurs_w6_capture(g->a.ea+128,6));
    CHECK(!spurs_w6_consume(g)); // ready count alone cannot expand
    u64 old=spurs_w6_capture(g->a.ea,6);spurs_w6_notify(old,0);CHECK(!spurs_w6_consume(g));
    AcquireSRWLockExclusive(&g->join_lock);
    HANDLE notification=CreateThread(NULL,0,notifier,&old,0,NULL);
    CHECK(WaitForSingleObject(notification,1000)==WAIT_OBJECT_0);CloseHandle(notification);
    ReleaseSRWLockExclusive(&g->join_lock); // notifier never takes this lock
    spurs_w6_notify(old,8);spurs_w6_notify(old,8);CHECK(spurs_w6_consume(g)==3 && g->remaining==4);
    CHECK(g->lane_in[1] && g->lane_in[2] && g->lane_in[3]);
    CHECK(finish(g,1));spurs_w6_notify(old,8);CHECK(!spurs_w6_consume(g));CHECK(wakes[1]==1);
    CHECK(finish(g,2) && finish(g,3) && finish(g,0));CHECK(ends==1 && !g->remaining && !g->w6_token && !bad);
    spurs_w6_notify(old,8);CHECK(!g->w6_token);g->busy=1;CHECK(spurs_pool_dispatch(g));
    CHECK(g->dispatch_n==101);spurs_w6_notify(old,8);CHECK(!spurs_w6_consume(g));
    CHECK(finish(g,0) && ends==2);
    // Defensive failed-CAS path: an already reserved/running lane must not
    // acquire a second remaining slot or event, even if marked excluded.
    setup(g);CHECK(spurs_pool_dispatch(g));g->lane_run[1]=1;g->remaining++;
    pending[1]=wakes[1]=1;spurs_w6_notify(spurs_w6_capture(g->a.ea,6),8);
    CHECK(spurs_w6_consume(g)==2 && g->remaining==4 && wakes[1]==1);
    for(unsigned i=0;i<4;i++)CHECK(finish(g,i));CHECK(ends==1 && !g->remaining && !bad);
    // Normal joins use the same live eligibility restrictions after expansion.
    setup(g);CHECK(spurs_pool_dispatch(g));spurs_w6_notify(spurs_w6_capture(g->a.ea,6),8);
    CHECK(spurs_w6_consume(g)==3);CHECK(finish(g,1));
    vm_base[g->a.ea+SPURS_WKL_INFO1+6*32+25]=0;
    CHECK(!spurs_group_join_locked(g,8));CHECK(!g->lane_run[1] && wakes[1]==1);
    g->lane_work[2]=1;
    CHECK(finish(g,0) && finish(g,2) && finish(g,3));CHECK(g->idle_streak[2]==0 && g->idle_streak[3]==21);
    setup(g);g->idle_streak[3]=0;CHECK(spurs_pool_dispatch(g));
    CHECK(g->remaining==2 && finish(g,0));
    vm_base[g->a.ea+SPURS_WKL_MAXCONT+6]=2;
    spurs_w6_notify(spurs_w6_capture(g->a.ea,6),8);CHECK(spurs_w6_consume(g)==1);
    CHECK(spurs_group_join_locked(g,8) && !g->lane_run[0] && g->remaining==2);
    CHECK(finish(g,1) && finish(g,3) && ends==1);
    // Live max, instance count, ready and priority reductions; event failure.
    for(unsigned which=0;which<6;which++) {
        setup(g);CHECK(spurs_pool_dispatch(g));u64 t=spurs_w6_capture(g->a.ea,6);
        if(which==0) vm_base[g->a.ea+SPURS_WKL_MAXCONT+6]=1;
        if(which==1) vm_base[g->a.ea+SPURS_NSPUS]=1;
        if(which==2) vm_base[g->a.ea+SPURS_WKL_READY1+6]=1;
        if(which==3) for(unsigned i=1;i<4;i++) vm_base[g->a.ea+SPURS_WKL_INFO1+6*32+24+i]=0;
        if(which==4) g->w6_lane_gen[1]=g->w6_lane_gen[2]=g->w6_lane_gen[3]=0;
        if(which==5) fail_event=1;
        spurs_w6_notify(t,8);CHECK(spurs_w6_consume(g)==(which==5?2:0));
        for(unsigned i=0;i<4;i++) if(g->lane_run[i]) CHECK(finish(g,i));
        CHECK(!g->remaining && !g->busy && ends==1 && !bad);
    }
    // Repeat a real notifier / last-return / consumer race; whichever wins,
    // every reserved wake is retired once and exactly one final end occurs.
    for(unsigned k=0;k<300;k++) {
        setup(g);CHECK(spurs_pool_dispatch(g));u64 t=spurs_w6_capture(g->a.ea,6);
        HANDLE a=CreateThread(NULL,0,notifier,&t,0,NULL);
        HANDLE b=CreateThread(NULL,0,returner,g,0,NULL);
        HANDLE c=CreateThread(NULL,0,consumer,g,0,NULL);
        HANDLE hs[3]={a,b,c};WaitForMultipleObjects(3,hs,TRUE,INFINITE);
        CloseHandle(a);CloseHandle(b);CloseHandle(c);
        for(unsigned i=1;i<4;i++) if(g->lane_run[i]) CHECK(finish(g,i));
        CHECK(!g->remaining && !g->busy && ends==1 && !g->w6_token && !bad);
    }
    VirtualFree(vm_base,0,MEM_RELEASE);
    puts("PASS actual scheduler: excluded args, stale token, live reductions, coalescing/budget/reset, event rollback, 300 notifier/return races");
    return 0;
}
'''

def main():
    s=(RT/'libs/spurs/cellSpurs.c').read_text()
    workload=re.search(r'typedef struct \{\n    int\s+in_use;.*?\} SpursWorkload;',s,re.S)[0]
    arg=re.search(r'struct spurs_pm_worker_arg \{.*?\n\};',s,re.S)[0]
    group=re.search(r'struct spurs_wkl_group \{.*?\n\};',s,re.S)[0]
    enum=re.search(r'enum \{\n    SPURS_WKL_READY1.*?\n\};',s,re.S)[0]
    text=PREFIX+workload+'\nstatic SpursWorkload s_workloads[16];\n'+enum+arg+group+'\nstatic struct spurs_wkl_group s_wkl_group[16];\n'+STUBS
    text+='\n#include "'+(RT/'libs/spurs/spurs_w6_reentry.h').as_posix()+'"\n'
    text+='\n'+function(s,'spurs_group_join_locked')+'\n'+function(s,'spurs_group_end')+'\n'+function(s,'spurs_pool_dispatch')+'\n'+MAIN
    with tempfile.TemporaryDirectory(prefix='w6-reentry-') as d:
        d=pathlib.Path(d);(d/'test.c').write_text(text)
        bat=d/'b.cmd';bat.write_text(f'@echo off\ncall "{native_w6.find_vs_vcvars()}" >nul 2>&1\n"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /O2 /MD /W0 /std:c17 /D_CRT_SECURE_NO_WARNINGS "{d / "test.c"}" /Fo"{d / "test.obj"}" /Fe"{d / "test.exe"}"\n')
        r=subprocess.run(['cmd','/c',str(bat)],capture_output=True,text=True)
        if r.returncode: print(r.stdout[-3000:],r.stderr[-3000:]);return r.returncode
        # mode, GT5P_W6_REENTER_MAX_EXTRA (None = unset) and the budget it must give
        for mode,env,want in (('off',None,0),('rollback',None,0),('cohrollback',None,0),('on','3',3),
                              ('on','0',0),('on','1',1),('on','',1),('on','9',0),('on','-1',0),('on','1x',0)):
            args=[mode] if env is None else [mode,env,str(want)]
            r=subprocess.run([str(d/'test.exe'),*args],capture_output=True,text=True,timeout=30)
            print(r.stdout,end='')
            if r.returncode:return r.returncode
    return 0
if __name__=='__main__':raise SystemExit(main())
