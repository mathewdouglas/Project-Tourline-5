"""PS3_HOST_AVOID_PPU: compile the production code on Windows and run each cached configuration in its own process.

- cellSpurs.c: the lane mask helper and the pool lane's startup and per-wake pin blocks, with topology and the affinity call faked;
- gt5p_present.cpp: option parsing, the mask and its publication, with the process mask and the guest's CPUs faked;
- device: the real helper and the real SetThreadAffinityMask, read back with GetThreadGroupAffinity.

Not covered: the wiring of a running engine (scripts/diag/lane_affinity.py reads the live masks).
"""
import pathlib
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import native_w6

HEAD = r'''
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <thread>
typedef uint32_t u32;
volatile unsigned long long g_spurs_lane_unpark[16][8];   // gt5p_unpark.cpp: 0, no lane is moved
'''


def lane_source():
    s = (ROOT / 'scratch/runtime/libs/spurs/cellSpurs.c').read_text()
    helper = s[s.index('volatile DWORD_PTR g_spurs_lane_allowed_mask'):s.index('static DWORD WINAPI spurs_pm_worker')]
    helper += s[s.index('static unsigned spurs_lane_race_free(void)'):s.index('struct spurs_pool_slot {')]
    pool = s[s.index('static DWORD WINAPI spurs_pool_lane'):]
    startup = pool[pool.index('    { const char* e = getenv("SPURS_LANE_CPUS")'):pool.index('    for (;;) {')]
    wake = pool[pool.index('        { static int pab = -1;'):pool.index('        /* SPURS_LANE_CYC=1:')]
    assert startup.count('SetThreadAffinityMask') == 2
    assert startup.count('spurs_lane_affinity_mask(') == 2
    assert wake.count('SetThreadAffinityMask') == 2
    assert wake.count('spurs_lane_affinity_mask(') == 2
    assert s.count('SetThreadAffinityMask') == 4  # no other place in the file changes a lane's mask
    return HEAD + r'''
static DWORD_PTR mask=0xFFF, submitted;
static int calls, fail_once, cpu_choice=0, prio=-99;
static DWORD_PTR real_set(HANDLE h,DWORD_PTR m) {return SetThreadAffinityMask(h,m);}
static DWORD_PTR fake_set(HANDLE h,DWORD_PTR m) {
    (void)h; submitted=m; calls++;
    if(fail_once) {fail_once=0;return 0;}
    DWORD_PTR old=mask;mask=m;return old;
}
static BOOL fake_process(HANDLE h,PDWORD_PTR p,PDWORD_PTR s) {
    (void)h;*p=*s=0xFFF;return TRUE;
}
static DWORD fake_ideal(HANDLE h,DWORD c) {(void)h;(void)c;return 0;}
static BOOL fake_priority(HANDLE h,int p) {(void)h;prio=p;return TRUE;}
static BOOL real_process(PDWORD_PTR p) {DWORD_PTR s;return GetProcessAffinityMask(GetCurrentProcess(),p,&s);}
#define SetThreadAffinityMask fake_set
#define GetProcessAffinityMask fake_process
#define SetThreadIdealProcessor fake_ideal
#define SetThreadPriority fake_priority
static int g_lane_pin;
static volatile long g_spurs_race_scope;
struct group {int unused;};
static struct group s_wkl_group[16];
static int spurs_lane_cpu(int w,int i) {(void)w;(void)i;return cpu_choice;}
static int spurs_lane_pin_scope_on(void) {
    return getenv("SPURS_LANE_PIN_SCOPE") && atoi(getenv("SPURS_LANE_PIN_SCOPE")) &&
           !getenv("SPURS_LANE_CPUS");
}
''' + helper + '''
static void startup(int w,int i) {struct group* g=&s_wkl_group[w];
''' + startup + '''}
static void wake(int w,int i) {struct group* g=&s_wkl_group[w];
''' + wake + r'''}
#define CHECK(x) do {if(!(x)) {fprintf(stderr,"FAIL line %d: %s mask=%llX submitted=%llX calls=%d\n",__LINE__,#x,(unsigned long long)mask,(unsigned long long)submitted,calls);return 1;}}while(0)
int main(int argc,char** argv) {
    CHECK(argc==2);const char* mode=argv[1];
    _putenv_s("SPURS_LANE_PIN","2");
    g_spurs_lane_allowed_mask=0xFC3;
    if(!strcmp(mode,"masks")) {
        CHECK(spurs_lane_affinity_mask(0xFFF)==0xFC3);
        CHECK(spurs_lane_affinity_mask(4)==0xFC3);
        CHECK(spurs_lane_affinity_mask(0)==0xFC3);
        for(unsigned b=0;b<64;b++) {
            DWORD_PTR p=(DWORD_PTR)1<<b;
            CHECK(spurs_lane_affinity_mask(p)==((p&0xFC3)?p:0xFC3));
        }
        g_spurs_lane_allowed_mask=0;
        CHECK(spurs_lane_affinity_mask(0xFFF)==0xFFF);
        CHECK(spurs_lane_affinity_mask(4)==4);
        CHECK(spurs_lane_affinity_mask(0)==0);
    } else if(!strcmp(mode,"scope") || !strcmp(mode,"off") || !strcmp(mode,"failure")) {
        _putenv_s("SPURS_LANE_PIN_SCOPE","1");
        if(!strcmp(mode,"off")) g_spurs_lane_allowed_mask=0;
        DWORD_PTR free_mask=g_spurs_lane_allowed_mask?0xFC3:0xFFF;
        startup(6,0);g_spurs_race_scope=1;
        if(!strcmp(mode,"failure")) {fail_once=1;wake(6,0);CHECK(mask==0xFFF);wake(6,0);CHECK(calls==2);}
        else wake(6,0);
        CHECK(mask==free_mask);CHECK(prio==THREAD_PRIORITY_NORMAL);int prev=calls;wake(6,0);CHECK(calls==prev);
        g_spurs_race_scope=0;wake(4,0);CHECK(mask==1);CHECK(prio==THREAD_PRIORITY_ABOVE_NORMAL);
        g_spurs_race_scope=1;wake(4,0);CHECK(mask==free_mask);CHECK(prio==THREAD_PRIORITY_NORMAL);
        wake(0,0);CHECK(mask==1);
        g_spurs_race_scope=0;wake(0,0);CHECK(mask==free_mask);
    } else if(!strcmp(mode,"race_free")) { /* SPURS_LANE_RACE_FREE: any CPU, above normal, in a race only */
        _putenv_s("SPURS_LANE_PIN_SCOPE","1");_putenv_s("SPURS_LANE_RACE_FREE","0,1,6");
        g_spurs_race_scope=1;const int w[]={0,1,6};
        for(int k=0;k<3;k++) {mask=4;prio=-99;std::thread([&]{wake(w[k],0);}).join();CHECK(mask==0xFC3);CHECK(prio==THREAD_PRIORITY_ABOVE_NORMAL);}
        wake(4,0);CHECK(mask==0xFC3);CHECK(prio==THREAD_PRIORITY_NORMAL);
        g_spurs_race_scope=0;wake(0,0);CHECK(mask==0xFC3);CHECK(prio==THREAD_PRIORITY_NORMAL);
        wake(4,0);CHECK(mask==1);CHECK(prio==THREAD_PRIORITY_ABOVE_NORMAL);
    } else if(!strcmp(mode,"late")) { /* a lane that woke before the ceiling was published comes under it at its next wake */
        _putenv_s("SPURS_LANE_PIN_SCOPE","1");g_spurs_lane_allowed_mask=0;g_spurs_race_scope=1;
        wake(6,0);CHECK(mask==0xFFF);g_spurs_lane_allowed_mask=0xFC3;wake(6,0);CHECK(mask==0xFC3);
    } else if(!strcmp(mode,"explicit")) {
        _putenv_s("SPURS_LANE_CPUS","2,0");_putenv_s("SPURS_LANE_CPU_HARD","1");
        startup(0,0);CHECK(mask==0xFC3);startup(0,1);CHECK(mask==1);
    } else if(!strcmp(mode,"static")) {
        cpu_choice=2;startup(0,0);CHECK(mask==0xFC3);
        cpu_choice=0;startup(0,0);CHECK(mask==1);
    } else if(!strcmp(mode,"ab1")) {
        _putenv_s("SPURS_LANE_PIN_AB","1");g_lane_pin=1;wake(0,0);CHECK(mask==1);
        g_lane_pin=0;wake(0,0);CHECK(mask==0xFC3);
    } else if(!strcmp(mode,"ab3")) {
        _putenv_s("SPURS_LANE_PIN_AB","3");g_lane_pin=1;wake(4,0);CHECK(mask==1);
        g_lane_pin=0;wake(4,0);CHECK(mask==0xFC3);wake(0,0);CHECK(mask==1);
    } else if(!strcmp(mode,"device")) {
        DWORD_PTR all=0;CHECK(real_process(&all));
        DWORD_PTR keep=all&~(all&(~all+1)); /* all but the lowest CPU */
        if(!keep) {printf("SKIP device: one CPU\n");return 0;}
        g_spurs_lane_allowed_mask=keep;GROUP_AFFINITY ga;
        CHECK(real_set(GetCurrentThread(),spurs_lane_affinity_mask(all)));
        CHECK(GetThreadGroupAffinity(GetCurrentThread(),&ga)&&ga.Mask==keep);
        CHECK(real_set(GetCurrentThread(),spurs_lane_affinity_mask(all&(~all+1)))); /* an excluded pin */
        CHECK(GetThreadGroupAffinity(GetCurrentThread(),&ga)&&ga.Mask==keep);
    } else return 2;
    printf("PASS %s\n",mode);return 0;
}
'''


def port_source():
    s = (ROOT / 'src/gt5p_present.cpp').read_text(encoding='utf-8')
    part = s[s.index('extern "C" DWORD_PTR ppu_sched_mask(void);'):s.index('static void sampler_lane_hook(void)\n{')]
    start = s[s.index('extern "C" void gt5p_start_present_thread(void)'):]
    # published on the caller's thread, after the no-present exit and before any thread starts
    assert start.index('GT5P_NO_PRESENT') < start.index('host_avoid_publish();') < start.index('CreateThread(')
    main = (ROOT / 'src/main.cpp').read_text(encoding='utf-8')
    assert main.index('ppu_thread_register_main()') < main.index('    gt5p_start_present_thread();')
    return HEAD + r'''
extern "C" {void (*g_spurs_lane_start_hook)(void); volatile DWORD_PTR g_spurs_lane_allowed_mask, g_rsx_replay_allowed_mask;}
static DWORD_PTR guest=0x3C, process_cpus=0xFFF, set_to; static int sampled;
static BOOL fake_process(HANDLE,PDWORD_PTR p,PDWORD_PTR q) {*p=*q=process_cpus;return TRUE;}
static DWORD_PTR fake_set(HANDLE,DWORD_PTR m) {set_to=m;return 1;}
#define GetProcessAffinityMask fake_process
#define SetThreadAffinityMask fake_set
extern "C" DWORD_PTR ppu_sched_mask(void) {return guest;}
''' + part.replace('static void sampler_lane_hook(void);', 'static void sampler_lane_hook(void) {sampled++;}') + r'''
#define CHECK(x) do {if(!(x)) {fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);return 1;}}while(0)
int main(int argc,char** argv) {
    CHECK(argc==2);const char* mode=argv[1];DWORD_PTR want=0;
    if(!strcmp(mode,"unset")) want=0xFC3; /* follows GT5P_W6_SPLIT, which is on when unset */
    else if(!strcmp(mode,"split0")) _putenv_s("GT5P_W6_SPLIT","0");
    else if(!strcmp(mode,"zero")) _putenv_s("PS3_HOST_AVOID_PPU","0");
    else if(!strcmp(mode,"on")) {_putenv_s("PS3_HOST_AVOID_PPU","1");want=0xFC3;}
    else if(!strcmp(mode,"restricted")) {_putenv_s("PS3_HOST_AVOID_PPU","1");process_cpus=0x55;guest=0x14;want=0x41;}
    else if(!strcmp(mode,"covered")) {_putenv_s("PS3_HOST_AVOID_PPU","1");process_cpus=0x3C;}
    else if(!strcmp(mode,"unpinned")) {_putenv_s("PS3_HOST_AVOID_PPU","1");guest=0;want=0xFFC;}
    else return 2;
    host_avoid_publish();
    CHECK(g_spurs_lane_allowed_mask==want);CHECK(g_rsx_replay_allowed_mask==want);CHECK((g_spurs_lane_start_hook!=0)==(want!=0));
    if(want) {g_spurs_lane_start_hook();CHECK(set_to==want);CHECK(!sampled);s_sampler_lanes=1;g_spurs_lane_start_hook();CHECK(sampled==1);}
    guest=1;CHECK(host_avoid_mask()==want); /* decided once */
    printf("PASS port %s\n",mode);return 0;
}
'''


def main():
    cases = ('masks', 'scope', 'off', 'failure', 'race_free', 'late', 'explicit', 'static', 'ab1', 'ab3', 'device')
    port = ('unset', 'split0', 'zero', 'on', 'restricted', 'covered', 'unpinned')
    with tempfile.TemporaryDirectory(prefix='host-avoid-') as tmp:
        p = pathlib.Path(tmp)
        (p / 'lane.cpp').write_text(lane_source())
        (p / 'port.cpp').write_text(port_source())
        (p / 'build.cmd').write_text('@echo off\ncall "' + native_w6.find_vs_vcvars() + '" >nul\n' + ''.join(
            '"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /O2 /MD /EHsc /W3 /D_CRT_SECURE_NO_WARNINGS '
            f'/Fe:{n}.exe {n}.cpp || exit /b 1\n' for n in ('lane', 'port')))
        subprocess.run(['cmd', '/c', str(p / 'build.cmd')], cwd=p, check=True)
        for case in cases:
            subprocess.run([str(p / 'lane.exe'), case], check=True)
        for case in port:
            subprocess.run([str(p / 'port.exe'), case], check=True)
    print(f'PASS: production lane affinity ({len(cases)} cases) and port option, mask and publication ({len(port)} cases)')


if __name__ == '__main__':
    main()
