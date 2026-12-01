#!/usr/bin/env python3
"""Private W6 scheduler/manager recorder. Never changes production sources.

build OUT [--base BUILD] compiles checked private copies of cellSpurs and wwsjob,
then relinks existing objects. No lift, PGO training or concurrency change.
read PREFIX.bin writes compact JSON; raw observations remain private.
"""
import argparse
import collections
import hashlib
import json
import pathlib
import re
import shutil
import struct
import subprocess

ROOT = pathlib.Path(__file__).resolve().parents[2]
RT = ROOT / "scratch/runtime"
CLANG = r"C:\Program Files\LLVM\bin\clang-cl.exe"
LLD = r"C:\Program Files\LLVM\bin\lld-link.exe"


def replace(s, old, new, count=1):
    assert s.count(old) == count, (old[:100], s.count(old), count)
    return s.replace(old, new)


HOST = r'''
extern volatile LONG w6sched_on;
void w6sched_emit(u32, const u32*, u32);
void w6sched_lane(u32, u32, u32);
/* Called under the EXISTING join_lock for D/j/N/T/W. Other fields, especially
 * lane_run/remaining and guest bytes, can change concurrently. This is NOT a
 * globally consistent snapshot. Before/after fields detect SOME races only. */
static void w6sched_snap(u32 kind, struct spurs_wkl_group* g, u32 detail, u32 allow) {
    if (g->a.wid != 6 || !w6sched_on) return;
    const u32 ea=g->a.ea, pri=ea+SPURS_WKL_INFO1+6*SPURS_WKL_INFO_SZ+0x18;
    u32 p[32]={ea,g->dispatch_n,(u32)g->a.arg,detail,g->lanes,allow,
        (u32)g->remaining,(u32)g->busy,pri,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
    p[9]=*(vm_base+ea+SPURS_WKL_MAXCONT+6);
    p[10]=*(vm_base+ea+SPURS_WKL_READY1+6); p[11]=*(vm_base+ea+SPURS_NSPUS);
    for (u32 i=0;i<8;i++) {
        p[12+i/4]=(p[12+i/4]<<8)|*(vm_base+pri+i);
        p[14+i/4]=(p[14+i/4]<<8)|s_workloads[6].priority[i];
        p[16+i/4]=(p[16+i/4]<<8)|g->idle_streak[i];
        if (g->lane_in[i]) p[18]|=1u<<i;
        if (g->lane_run[i]) p[19]|=1u<<i;
        if (g->lane_go[i]) p[20]|=1u<<i;
        if (g->lane_work[i]) p[21]|=1u<<i;
    }
    p[22]=g->dispatch_n; p[23]=(u32)g->remaining; p[24]=(u32)g->busy;
    p[25]=*(vm_base+ea+SPURS_WKL_READY1+6);
    p[26]=*(vm_base+ea+SPURS_WKL_MAXCONT+6);
    /* host-table owner/source identity; all eight actual guest bytes above */
    p[27]=s_workloads[6].spurs_ea; p[28]=s_workloads[6].maxContention;
    w6sched_emit(kind,p,32);
}
'''


def host_source(s):
    s = replace(s, 'static struct spurs_wkl_group s_wkl_group[CELL_SPURS_MAX_WORKLOAD];',
                HOST + '\nstatic struct spurs_wkl_group s_wkl_group[CELL_SPURS_MAX_WORKLOAD];')
    s = replace(s, 'static int spurs_group_join_locked(struct spurs_wkl_group* g, u8 value)\n{',
                'static int spurs_group_join_locked(struct spurs_wkl_group* g, u8 value)\n{\n    w6sched_snap(\'j\',g,value,0);')
    s = replace(s, "if (r <= 0) { spurs_kev", "if (r <= 0) { w6sched_snap('T',g,value,0); spurs_kev")
    s = replace(s, 'if (got < 0) {                                    /* nobody to send: give the slot back */',
                "if (got < 0) { w6sched_snap('N',g,value,0); /* existing temporary remaining slot is still held */")
    s = replace(s, 'SetEvent(g->lane_go[got]);', "w6sched_snap('W',g,(u32)got,0);\n        SetEvent(g->lane_go[got]);")
    s = replace(s, 'static void spurs_group_end(struct spurs_wkl_group* g)\n{',
                "static void spurs_group_end(struct spurs_wkl_group* g)\n{\n    w6sched_snap('E',g,0,0);")
    s = replace(s, 'for (u32 i = 0; i < n; i++) if (g->lane_in[i]) SetEvent(g->lane_go[i]);',
                "w6sched_snap('D',g,prune,allow);\n    for (u32 i = 0; i < n; i++) if (g->lane_in[i]) SetEvent(g->lane_go[i]);")
    s = replace(s, "PS3_CHAINREC('l', (u32)((g - s_wkl_group) << 8 | i), g->dispatch_n, 0, 0);",
                "PS3_CHAINREC('l', (u32)((g - s_wkl_group) << 8 | i), g->dispatch_n, 0, 0);\n    if (g->a.wid==6) { w6sched_lane(g->a.ea,g->dispatch_n,(u32)i); w6sched_snap('l',g,(u32)i,0); }")
    s = replace(s, "PS3_CHAINREC('L', (u32)((g - s_wkl_group) << 8 | i), g->dispatch_n, 0, 0);",
                "PS3_CHAINREC('L', (u32)((g - s_wkl_group) << 8 | i), g->dispatch_n, 0, 0);\n    w6sched_snap('L',g,(u32)i,0);")
    # K is after the real lazy ready store and barrier, before its existing kick.
    decl = 'static void spurs_ready_store(u32 ea, u32 wid, u8 value)'
    s = replace(s, decl, 'extern volatile LONG w6sched_on;\nvoid w6sched_emit(u32,const u32*,u32);\n'+decl)
    s = replace(s, 'MemoryBarrier();\n          if (skip && spurs_wkl_busy',
                "MemoryBarrier();\n          if (wid==6 && w6sched_on) { u32 p[4]={ea,wid,value,old_r}; w6sched_emit('K',p,4); }\n          if (skip && spurs_wkl_busy")
    # Ready-line callback already runs after a committed coherence write. Record
    # transitions only, using its validated instance and existing byte reads.
    s = replace(s, 'shadow[k][w] = v;', "if (w==6 && v!=shadow[k][w] && w6sched_on) { u32 p[4]={s_inst[k].ea,6,v,shadow[k][w]}; w6sched_emit('r',p,4); }\n            shadow[k][w] = v;")
    return s


def manager_source(s):
    s = 'extern volatile long w6sched_on;\nstruct spu_context;\nvoid w6sched_manager(struct spu_context*, unsigned);\n' + s
    # Sparse semantic decisions; no hook on a DMA or instruction loop.
    for pc in ('250C','2518','3080','31B0','3298','342C','2CF0','2560','25E8','355C'):
        key = f'void gt5p_wwsjob_spu_func_0000{pc}(spu_context* ctx) {{'
        s = replace(s, key, key+f'\n        if (w6sched_on) w6sched_manager(ctx,0x{pc});')
    key = '        if (ctx->gpr[3]._u16[0] == 0) { ctx->pc = 0x250C;'
    s = replace(s, key, '        if (w6sched_on) w6sched_manager(ctx,0x2460);\n'+key)
    key = '        if (ctx->gpr[56]._u16[0] == 0) { ctx->pc = 0x2498;'
    s = replace(s, key, '        if (w6sched_on) w6sched_manager(ctx,0x24F4);\n'+key)
    key = '        spu_ls_write128(ctx, 0x14D0, ctx->gpr[51]);\n        SPU_RET_REG(ctx, 6);'
    # First occurrence is the SUCCESSFUL type-1 claim after PUTLLC stat==0.
    assert s.count(key)==2
    s = s.replace(key, '        if (w6sched_on) w6sched_manager(ctx,0x24B8);\n'+key, 1)
    key='        ctx->gpr[0] = spu_ila(0x3520);'
    s=replace(s,key,'        if (w6sched_on) w6sched_manager(ctx,0x34B9); /* committed retirement site ID */\n'+key)
    return s


def build(out, base, reentry=False):
    assert out.resolve() not in (base.resolve(), ROOT / 'build')
    assert not (out/'gt5.exe').exists(), 'use a new staging directory'
    out.mkdir(parents=True, exist_ok=True)
    cmds = subprocess.check_output(['ninja','-t','commands','gt5.exe'], cwd=base, text=True).splitlines()
    extra=[]; swaps={}; evidence={}
    jobs=[
        (r'libs\spurs\cellSpurs.c', RT/'libs/spurs/cellSpurs.c', host_source),
        (r'spu_lifted\wwsjob\spu_recomp.c',ROOT/'generated/spu_lifted/wwsjob/spu_recomp.c',manager_source)]
    if reentry:
        assert 'GT5P_TARGET:STRING=BCUS98114-v104' in (base/'CMakeCache.txt').read_text()
        jobs.append((r'src\main.cpp',ROOT/'src/main.cpp',lambda s:s))
    for suffix, source, patch in jobs:
        original=source.read_text(); modified=patch(original)
        # Resolve source-local includes before moving the translation unit.
        def inc(m):
            target=source.parent/m[1]
            return '#include "'+target.resolve().as_posix()+'"' if target.exists() else m[0]
        modified=re.sub(r'#include "([^"]+)"',inc,modified)
        target=out/(source.stem+source.suffix); target.write_text(modified)
        line=next(c for c in cmds if c.rstrip().endswith(suffix))
        # Use this base's real compile flags, retaining any profile wrapper.
        line=re.sub(r'-clang:-M[DTF]\S*','',line)
        obj=out/(source.stem+'.obj')
        oldobj=re.search(r'/Fo(\S+)',line)[1]
        line=line[:line.index(' -c -- ')]
        line=line.replace('/Fo'+oldobj,'/Fo'+str(obj))
        if suffix==r'src\main.cpp': line+=r' -DGT5P_TARGET_KEY=\"BCUS98114-v104\"'
        with (out/(source.stem+'.compile.log')).open('w') as log:
            subprocess.run(line+' -c -- "'+str(target)+'"',cwd=base,check=True,stdout=log,stderr=subprocess.STDOUT)
        if suffix.startswith('spu_lifted') or suffix==r'src\main.cpp': swaps[oldobj]=str(obj)
        else: extra.append(str(obj)) # supplies every cellSpurs symbol before static lib extraction
        evidence[str(source.relative_to(ROOT))]=hashlib.sha256(source.read_bytes()).hexdigest()
    probe=ROOT/'scripts/diag/w6_sched_probe.cpp'; obj=out/'probe.obj'
    subprocess.run(f'"{CLANG}" /nologo /O2 /DNDEBUG /MD /EHsc /std:c++17 /W3 /I"{RT / "runtime/spu"}" /I"{RT / "include"}" /c "{probe}" /Fo"{obj}"',check=True)
    extra.append(str(obj))
    lines=(base/'build.ninja').read_text().splitlines(); ix=next(i for i,l in enumerate(lines) if l.startswith('build gt5.exe: '))
    inputs=lines[ix].split(': ',1)[1].split('|')[0].split()[1:]
    libs=next(l for l in lines[ix:] if l.strip().startswith('LINK_LIBRARIES')).split('=',1)[1].split()
    objs=[swaps.get(x,x) for x in inputs]; assert sum(x in swaps for x in inputs)==1+int(reentry)
    rsp=out/'link.rsp'; rsp.write_text('\n'.join(objs+extra+libs))
    import sys
    sys.path.insert(0,str(ROOT/'scripts/test')); import native_w6
    bat=out/'link.cmd'; bat.write_text(f'@echo off\ncall "{native_w6.find_vs_vcvars()}" >nul\n"{LLD}" /nologo @"{rsp}" /out:"{out / "gt5.exe"}" /MAP:"{out / "gt5.map"}" /machine:x64 /INCREMENTAL:NO /subsystem:console /call-graph-profile-sort:no\n')
    subprocess.run(['cmd','/c',str(bat)],cwd=base,check=True)
    for f in base.glob('*.dll'): shutil.copy2(f,out)
    evidence['base']=str(base); evidence['exe_sha256']=hashlib.sha256((out/'gt5.exe').read_bytes()).hexdigest()
    for src in (probe,RT/'libs/spurs/spurs_w6_reentry.h'):
        if src.exists():evidence[str(src.relative_to(ROOT))]=hashlib.sha256(src.read_bytes()).hexdigest()
    (out/'provenance.json').write_text(json.dumps(evidence,indent=2))
    print(json.dumps(evidence,indent=2))


def records(path):
    data=path.read_bytes(); h=struct.unpack_from('<8Q',data)
    assert h[0]==0x3144454843533657 and h[7]==248
    assert len(data)==64+min(h[4],65536)*248
    rows=[]
    for off in range(64,len(data),248):
        q,tid,k,n,seq,*p=struct.unpack_from('<Q60I',data,off)
        assert n<=56
        rows.append(dict(q=q,tid=tid,k=chr(k),seq=seq,p=p[:n]))
    return h,sorted(rows,key=lambda r:(r['q'],r['seq']))


def read(path):
    h,rows=records(path)
    result={'window_ms':(h[3]-h[2])*1000/h[1], 'records':len(rows), 'dropped':h[5], 'quiesce_waits':h[6],
            'kinds':dict(collections.Counter(r['k'] for r in rows))}
    host=[r for r in rows if r['k'] in 'DjNTWElL']; managers=[r for r in rows if r['k']=='M']
    result['priorities']=sorted({(f'{r["p"][8]:08X}',f'{r["p"][12]:08X}{r["p"][13]:08X}',f'{r["p"][14]:08X}{r["p"][15]:08X}') for r in host})
    result['dispatch_shapes']=dict(collections.Counter(f'max={r["p"][9]} ready={r["p"][10]} n={r["p"][4]} allow={r["p"][5]:02X} in={r["p"][18]:02X}' for r in host if r['k']=='D'))
    # IDs identify inserted semantic sites, not ctx->pc. 2460 is after decode
    # (branch at 2480); legacy id 24F4 is before the dependency branch at 2504.
    result['manager_sites']=dict(collections.Counter(f'{r["p"][3]:04X}' for r in managers))
    result['decisions_by_lane']=dict(collections.Counter(f'lane={r["p"][2]} type={r["p"][38]&65535}' for r in managers if r['p'][3]==0x2460))
    result['refused_joins']=len([r for r in host if r['k']=='N'])
    result['snapshot_changes']=sum(p[1]!=p[22] or p[6]!=p[23] or p[7]!=p[24] or p[10]!=p[25] or p[9]!=p[26] for p in (r['p'] for r in host))
    # Intentionally a locator only: analyzer never promotes a later lane-0 claim
    # to proof of simultaneous eligibility/claimability for an absent lane.
    candidates=[]
    for r in host:
        p=r['p']
        if r['k']!='N' or p[18]==(1<<p[4])-1: continue
        later=next((m for m in managers if m['q']>r['q'] and m['p'][0:2]==p[0:2] and m['p'][3]==0x24B8),None)
        if later:
            candidates.append({'ea':f'{p[0]:08X}','gen':p[1],'seq':r['seq'],'qpc':r['q'], 'selected':p[18],
                               'run':p[19],'remaining_including_join_reservation':p[6], 'claim_seq':later['seq'],
                               'claim_after_us':(later['q']-r['q'])*1e6/h[1]})
    result['refused_then_later_claim_same_pass']=len(candidates); result['representatives']=candidates[:8]
    result.update(causal_summary(rows,h[1]))
    result.update(claim_checks(rows))
    dest=path.with_suffix('.json');dest.write_text(json.dumps(result,indent=2));print(json.dumps(result,indent=2))


def claim_checks(rows):
    """Sparse live invariants. Unmatched window edges stay separate from errors.
    Retirement site 34B9 is reached only AFTER its PUTLLC succeeded. Saved
    per-context retirement identity carries its claim epoch across list switches.
    """
    counts=collections.Counter();claims=set();pending={}; retired=set();dispatch={};expanded=set()
    for r in rows:
        p=r['p'];ctx=(r['tid'],p[0],p[2]) # persistent lane context may span dispatches
        if r['k']=='D':dispatch[tuple(p[:2])]=p[18]
        if r['k']=='l':
            initial=dispatch.get(tuple(p[:2]))
            if initial is not None and not (initial & (1<<p[3])):expanded.add((p[0],p[1],p[3]))
        if r['k']!='M':continue
        site=p[3]
        if site==0x24B8:
            q=p[8];idx=p[39]&65535;hd=p[41]
            key=(hd,q,p[9],p[18+q],idx)
            if key in claims:counts['duplicate_committed_claim_keys']+=1
            claims.add(key)
            live=(hd,q,idx)
            if live in pending:counts['reused_unretired_queue_index']+=1
            pending[live]=(ctx,key)
        if site==0x31B0 and (p[0],p[1],p[2]) in expanded:counts['expanded_lane_launches']+=1
        if site==0x34B9:
            key=(p[52]&~127,p[52]&127,p[53]&65535)
            old=pending.pop(key,None)
            if old is None:counts['retirement_without_observed_claim_window_edge']+=1
            elif old[0]!=ctx:counts['retirement_context_mismatch']+=1
            retired.add((ctx,*key));counts['committed_retirements']+=1
        if site==0x2560 and p[52]:
            key=(p[52]&~127,p[52]&127,p[53]&65535)
            if (ctx,*key) not in retired:counts['dependency_before_observed_retirement_or_window_edge']+=1
    return {'claim_checks':dict(counts),'unique_committed_claims':len(claims),
            'unretired_claims_at_window_end':len(pending),'expanded_lanes_by_pass':sorted(expanded),
            'claim_check_limits':'Window edges and unobserved producer/consumer commits are not complete publication verification.'}


def causal_summary(rows, freq):
    """Require complete observed host passes and actual successful claims.
    This identifies excluded scheduling opportunities, not safe parallel bodies.
    The queue reservation snapshot and later commit are distinct observations.
    """
    launches=collections.Counter(); active={}; spans=[]
    for r in rows:
        if r['k']!='M': continue
        p=r['p']; key=(r['tid'],p[0],p[1])
        if p[3]==0x31B0: launches[p[2]]+=1; active[key]=r['q']
        if p[3]==0x3298 and key in active: spans.append((active.pop(key),r['q']))
    running=peak=0
    for _,delta in sorted([(a,1) for a,b in spans]+[(b,-1) for a,b in spans]):
        running+=delta; peak=max(peak,running)
    passes=collections.defaultdict(list)
    for r in rows:
        if r['k'] in 'DjNTWElL' or r['k']=='M': passes[tuple(r['p'][:2])].append(r)
    count=collections.Counter(); examples=[]; retries=[]; queues=set(); nojobs=collections.Counter(); candidate_passes=set()
    notifications=[r for r in rows if r['k'] in 'Kr']
    for key, rr in passes.items():
        d=next((r for r in rr if r['k']=='D'),None)
        e=next((r for r in rr if r['k']=='E'),None)
        if not d or not e: count['window_edge_passes']+=1; continue
        count['complete_passes']+=1; p=d['p']; requested=(1<<min(p[4],8))-1
        notices=[r for r in notifications if r['p'][0]==key[0] and d['q']<=r['q']<=e['q']]
        count['ready_notifications_in_complete_pass_time_intervals']+=len(notices)
        priorities=(p[12].to_bytes(4,'big')+p[13].to_bytes(4,'big'))
        eligible=sum((1<<i) for i in range(min(p[4],p[9],p[11],8))
                     if priorities[i] and (i==0 or p[5] & (0x80>>i)))
        excluded=eligible & ~p[18]
        last_n=None; last_dec={}; decisions={}; blocked={}
        for r in rr:
            a=r['p']
            if r['k']=='N': last_n=r
            if r['k']!='M': continue
            lane,site=a[2:4]
            if lane!=a[4]: count['virtual_lane_mismatch']+=1
            if site==0x2460:
                last_dec[lane]=r
                decisions[lane]=a[38]&65535
            if site==0x24F4: blocked[lane]=bool(a[44]&65535) # logical hook id, actual branch 0x2504
            if site==0x250C:
                nojobs[f'lane={lane} '+('dependency_nonzero' if decisions.get(lane)==2 and blocked.get(lane)
                                       else 'zero_entry' if decisions.get(lane)==0 else 'unclassified')]+=1
            if site!=0x24B8: continue
            q=a[8]; epoch=a[9]
            if q<4: queues.add((f'{a[5]:08X}',q,f'{epoch:08X}',f'{a[18+q]:08X}'))
            dec=last_dec.get(lane)
            if not excluded or not last_n or not dec or dec['q']<=last_n['q']: continue
            # A new type-1 queue reservation decision after an unsuccessful join,
            # followed by a successful PUTLLC. lane_in cannot change mid-pass.
            if dec['p'][38]&65535 != 1: continue
            def changed(p): return p[1]!=p[22] or p[6]!=p[23] or p[7]!=p[24] or p[10]!=p[25] or p[9]!=p[26]
            if changed(d['p']) or changed(last_n['p']) or last_n['p'][18]!=p[18]:
                count['ambiguous_claim_candidates']+=1; continue
            count['claims_after_refused_join_with_excluded_eligible_lanes']+=1
            candidate_passes.add(key)
            if not any(x['k']=='W' for x in rr): count['such_claims_in_pass_without_join_wake']+=1
            if len(examples)<4:
                notice=next((r for r in reversed(notices) if r['q']<last_n['q']),None)
                examples.append({'ea':f'{key[0]:08X}','gen':key[1], 'requested':requested,'eligible_by_priority_and_host_mask':eligible,
                    'selected':p[18], 'excluded':excluded,'idle_streak':f'{p[16]:08X}{p[17]:08X}',
                    'join_refused_seq':last_n['seq'], 'decision_seq':dec['seq'],'committed_claim_seq':r['seq'],
                    'join_to_decision_us':(dec['q']-last_n['q'])*1e6/freq,'decision_to_commit_us':(r['q']-dec['q'])*1e6/freq,
                    'queue_ea':f'{a[5]:08X}','queue':q,'epoch':f'{epoch:08X}',
                    'preceding_ready_notification_candidate':{'seq':notice['seq'],'kind':notice['k'],
                         'value':notice['p'][2],'old':notice['p'][3]} if notice else None,
                    'reservation_row_words':[f'{x:08X}' for x in dec['p'][22+q*4:26+q*4]],
                    'descriptor_words':[f'{dec["p"][x]:08X}' for x in (38,52,53,54)]})
        if p[18]==requested and requested>1:
            lanes={}
            for lane in range(min(p[4],8)):
                ms=[r for r in rr if r['k']=='M' and r['p'][2]==lane]
                le=next((r for r in rr if r['k']=='l' and r['p'][3]==lane),None)
                lx=next((r for r in rr if r['k']=='L' and r['p'][3]==lane),None)
                lanes[str(lane)]={'types':[r['p'][38]&65535 for r in ms if r['p'][3]==0x2460],
                    'dependency_results':[r['p'][44]&65535 for r in ms if r['p'][3]==0x24F4],
                    'body_starts':sum(r['p'][3]==0x31B0 for r in ms),
                    'run_us':(lx['q']-le['q'])*1e6/freq if le and lx else None}
            later=next((r for r in rows if r['q']>e['q'] and r['k']=='M' and r['p'][3]==0x24B8),None)
            retries.append({'gen':key[1],'lanes':lanes,'next_claim_after_pass_end_us':(later['q']-e['q'])*1e6/freq if later else None})
    count['passes_with_such_claims']=len(candidate_passes)
    return {'causal_counts':dict(count),'causal_examples':examples,'full_lane_attempts':retries,
            'manager_launches_by_lane':dict(launches),'complete_launch_return_spans':len(spans),
            'peak_launch_return_span_overlap_includes_setup':peak,
            'terminal_no_job_reasons':dict(nojobs),'claim_queue_generations':sorted(queues)}


if __name__=='__main__':
    ap=argparse.ArgumentParser(); sub=ap.add_subparsers(dest='cmd',required=True)
    b=sub.add_parser('build'); b.add_argument('out',type=pathlib.Path); b.add_argument('--base',type=pathlib.Path,default=ROOT/'build');b.add_argument('--reentry',action='store_true')
    b=sub.add_parser('read'); b.add_argument('path',type=pathlib.Path)
    a=ap.parse_args()
    build(a.out.resolve(),a.base.resolve(),a.reentry) if a.cmd=='build' else read(a.path)
