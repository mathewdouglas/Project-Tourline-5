r"""Why the shipped computed-branch bypass (SPU_IB_DIRECT, scripts/spu_ib_direct.py) changes little on W6.

  w6_ibd_audit.py <fixture dir, e.g. scratch/pv/w6_fixtures> [--json OUT]

Offline only. Builds the complete-operation replay harness of scripts/test/w6_replay.py (unchanged oracle) against a
PRIVATE copy of generated/spu_lifted/b0173BF00/spu_recomp.c in a temporary folder, in which each rewritten site's
guard call spu_ib_direct_ok(ctx, SITE, target) is renamed to a probe that records (site, target, per-context guard
state) and returns 0, so execution takes the trampoline exactly as the harness always does. Generated sources,
fixtures and the runtime are not modified.

Per fixture and in total it reports:
  - hops: every transfer the harness's drain/main loop makes through a trampoline function or lookup (the replay's
    analogue of the runtime's g_spu_hops; the harness has no native kernels or IRQ delivery);
  - spu_indirect_branch calls (all computed-branch tails), and how many came from a rewritten site;
  - per rewritten site: executions, distinct targets, executions whose target is in the site's compiled case list
    (parsed from the same source), and the per-context guard terms the replay can evaluate:
    irq_saved, an enabled pending event (int_enable && event_status & event_mask);
  - the most frequent (site, target) pairs whose target is NOT in the case list, with the function entries the
    target belongs to (a target that is a registered lifted entry could be a candidate; anything else is not).
Guard terms that depend on runtime globals (g_spu_fast, g_spu_tlc_fast, task registration, lockstep, stack reset,
policy-flow capture) and on the resident code spans are NOT modelled by the harness: they are reported as such.
"""
import argparse
import collections
import json
import pathlib
import re
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts' / 'test'))
import w6_replay as wr  # noqa: E402

SITE_RX = re.compile(r'spu_ib_direct_ok\(ctx, 0x([0-9A-F]+)u, _ibt\)\) switch \(_ibt\) \{(.*?)default:', re.S)
CASE_RX = re.compile(r'case 0x([0-9A-F]+)u:')
ENTRY_RX = re.compile(r'\{ 0x([0-9A-Fa-f]+)u, gt5p_b0173BF00_spu_func_')

PROBE_H = r'''
#include <stdint.h>
#include "spu_context.h"
void w6ibd_rec(spu_context* ctx, uint32_t site, uint32_t target);
static inline int w6ibd_probe(spu_context* ctx, uint32_t site, uint32_t target) { w6ibd_rec(ctx, site, target); return 0; }
'''

RECORDER_C = r'''
/* ---- w6_ibd_audit additions (host-only counters; no guest state changed) ---- */
static unsigned long long s_hops, s_ib_calls, s_ib_from_site, s_lookup_hops;
static uint32_t s_last_site_pending = 0xFFFFFFFFu;
static unsigned long long s_delta[5];
typedef struct { uint32_t site, target; unsigned long long n, irq_saved, pending; } SiteRec;
static SiteRec s_sr[1 << 16];
void w6ibd_rec(spu_context* ctx, uint32_t site, uint32_t target) {
    uint32_t h = (site * 2654435761u ^ target * 40503u) & 0xFFFFu;
    while (s_sr[h].n && (s_sr[h].site != site || s_sr[h].target != target)) h = (h + 1) & 0xFFFFu;
    s_sr[h].site = site; s_sr[h].target = target; s_sr[h].n++;
    if (ctx->irq_saved) s_sr[h].irq_saved++;
    if (ctx->int_enable && (ctx->event_status & ctx->event_mask)) s_sr[h].pending++;
    s_last_site_pending = site;
    { const uint32_t lr = ctx->gpr[0]._u32[0] & 0x3FFFCu; const int32_t d = (int32_t)(target - lr);
      int k = d == 0 ? 0 : d == 4 ? 1 : d == 8 ? 2 : (d > 8 && d <= 64) ? 3 : 4; s_delta[k]++; }
}
static void w6ibd_dump(void) {
    const char* p = getenv("W6IBD_OUT");
    FILE* f = p ? fopen(p, "w") : NULL;
    if (!f) return;
    fprintf(f, "TOTAL hops=%llu lookup_hops=%llu ib_calls=%llu ib_from_site=%llu d0=%llu d4=%llu d8=%llu dnear=%llu dother=%llu\n",
            s_hops, s_lookup_hops, s_ib_calls, s_ib_from_site, s_delta[0], s_delta[1], s_delta[2], s_delta[3], s_delta[4]);
    for (unsigned i = 0; i < (1u << 16); ++i)
        if (s_sr[i].n) fprintf(f, "S %X %X %llu %llu %llu\n", s_sr[i].site, s_sr[i].target, s_sr[i].n, s_sr[i].irq_saved, s_sr[i].pending);
    fclose(f);
}
'''


def build(tdir: pathlib.Path):
    src = wr.W6_SRC.read_text(encoding='utf-8', errors='surrogateescape')
    n_sites = src.count('spu_ib_direct_ok(ctx, ')
    priv = tdir / 'b0173BF00_probe.c'
    priv.write_text('#include "w6ibd.h"\n' + src.replace('spu_ib_direct_ok(ctx, ', 'w6ibd_probe(ctx, '),
                    encoding='utf-8', errors='surrogateescape')
    (tdir / 'w6ibd.h').write_text(PROBE_H, encoding='utf-8')
    h = wr.HARNESS_C
    edits = [
        # every indirect-branch tail; a site's probe runs immediately before its tail sets the trampoline
        ('void spu_indirect_branch(spu_context* ctx) {\n',
         'void spu_indirect_branch(spu_context* ctx) {\n    s_ib_calls++; if (s_last_site_pending != 0xFFFFFFFFu) { s_ib_from_site++; s_last_site_pending = 0xFFFFFFFFu; }\n'),
        # transfers in the drain loop and the main loop
        ('            spu_fn f = g_spu_trampoline_fn;\n            g_spu_trampoline_fn = NULL;\n            f(ctx);',
         '            spu_fn f = g_spu_trampoline_fn;\n            g_spu_trampoline_fn = NULL;\n            s_hops++; f(ctx);'),
        ('            spu_fn f = lookup_fn(ctx->pc);\n            if (!f) {',
         '            spu_fn f = lookup_fn(ctx->pc); s_hops++; s_lookup_hops++;\n            if (!f) {'),
        ('            spu_fn fn = g_spu_trampoline_fn;\n            g_spu_trampoline_fn = NULL;\n            fn(&ctx);',
         '            spu_fn fn = g_spu_trampoline_fn;\n            g_spu_trampoline_fn = NULL;\n            s_hops++; fn(&ctx);'),
        ('            spu_fn fn = lookup_fn(ctx.pc);\n            if (!fn) { fprintf(stderr, "missing fn at pc=0x%05X\\n", ctx.pc); return 2; }',
         '            spu_fn fn = lookup_fn(ctx.pc); s_hops++; s_lookup_hops++;\n            if (!fn) { fprintf(stderr, "missing fn at pc=0x%05X\\n", ctx.pc); return 2; }'),
        ('int main(int argc, char** argv) {\n', RECORDER_C + 'int main(int argc, char** argv) {\n    atexit(w6ibd_dump);\n'),
    ]
    for a, b in edits:
        if h.count(a) != 1:
            raise SystemExit(f'harness anchor not found exactly once: {a[:60]!r}')
        h = h.replace(a, b)
    # s_last_site_pending is used in spu_indirect_branch above main; declare it early
    h = h.replace(RECORDER_C, '')  # moved: definitions must precede use
    h = h.replace('/* Global runtime symbols expected by lifted SPU TUs */', RECORDER_C + '\n/* Global runtime symbols expected by lifted SPU TUs */', 1)
    hc = tdir / 'harness.c'
    hc.write_text(h, encoding='utf-8')
    exe = tdir / 'w6_ibd.exe'
    inc = [f'-I{wr.RUNTIME / "include"}', f'-I{wr.RUNTIME / "runtime" / "spu"}', f'-I{wr.RUNTIME / "runtime" / "ppu"}',
           f'-I{ROOT / "src"}', f'-I{tdir}', f'-I{wr.W6_SRC.parent}']
    vcvars = r'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat'
    bat = tdir / 'build.cmd'
    bat.write_text(f'@echo off\r\ncall "{vcvars}" >nul\r\n"{wr.CLANG_CL}" /nologo /O2 /Ob2 /DNDEBUG /std:c17 -MD -msse4.1 '
                   f'-D_CRT_SECURE_NO_WARNINGS -DSPU_CODEGEN_HELPERS -DSPU_LS_NO_PROBES ' + ' '.join(f'"{x}"' for x in inc) +
                   f' "{hc}" "{wr.WWS_SRC}" "{priv}" /Fe:"{exe}"\r\n', encoding='utf-8')
    r = subprocess.run(['cmd', '/c', str(bat)], capture_output=True, text=True, timeout=300)
    if r.returncode:
        raise SystemExit('compile failed:\n' + r.stdout[-3000:] + r.stderr[-3000:])
    return exe, n_sites, src


def main():
    ap = argparse.ArgumentParser(); ap.add_argument('fixtures', type=pathlib.Path); ap.add_argument('--json')
    a = ap.parse_args()
    files = sorted(a.fixtures.glob('w6_job_*.bin'))
    if not files:
        sys.exit('no fixtures')
    with tempfile.TemporaryDirectory(prefix='w6ibd_') as td:
        tdir = pathlib.Path(td)
        exe, n_sites, src = build(tdir)
        cand = {int(m.group(1), 16): {int(c, 16) for c in CASE_RX.findall(m.group(2))} for m in SITE_RX.finditer(src)}
        entries = {int(x, 16) & 0x3FFFC for x in ENTRY_RX.findall(src)}
        tot = collections.Counter(); pairs = collections.Counter(); flags = collections.Counter(); per = []
        for fp in files:
            out = tdir / (fp.stem + '.txt')
            r = subprocess.run([str(exe), str(fp)], capture_output=True, text=True, timeout=120, env={**__import__('os').environ, 'W6IBD_OUT': str(out)})
            ok = 'TRANSCRIPT_HANDOFF_MATCH' in r.stdout
            lines = out.read_text().splitlines()
            t = dict(kv.split('=') for kv in lines[0].split()[1:])
            fsite = collections.Counter(); fin = 0
            for l in lines[1:]:
                _, s, tg, n, irq, pend = l.split()
                s, tg, n, irq, pend = int(s, 16), int(tg, 16), int(n), int(irq), int(pend)
                pairs[(s, tg)] += n; fsite[s] += n
                flags['irq_saved'] += irq; flags['pending'] += pend
                if tg in cand.get(s, ()):
                    fin += n
            hops = int(t['hops']); fs = sum(fsite.values())
            per.append({'fixture': fp.name, 'oracle_match': ok, 'hops': hops, 'ib_calls': int(t['ib_calls']),
                        'site_execs': fs, 'site_execs_target_in_list': fin})
            for k in ('hops', 'ib_calls', 'lookup_hops', 'd0', 'd4', 'd8', 'dnear', 'dother'):
                tot[k] += int(t[k])
            tot['site_execs'] += fs; tot['in_list'] += fin
    print(f'W6 TU: {n_sites} rewritten sites, {len(cand)} parsed with case lists, {len(entries)} registered lifted entries')
    for p in per:
        print(f"  {p['fixture']}: oracle {'MATCH' if p['oracle_match'] else 'FAIL'} hops {p['hops']} ib_calls {p['ib_calls']} "
              f"site execs {p['site_execs']} (target in list {p['site_execs_target_in_list']})")
    print(f"TOTAL hops {tot['hops']} (lookup {tot['lookup_hops']}), ib_calls {tot['ib_calls']}, rewritten-site executions "
          f"{tot['site_execs']} = {tot['site_execs'] / max(tot['hops'], 1):.1%} of hops; target in the site's case list "
          f"{tot['in_list']} = {tot['in_list'] / max(tot['site_execs'], 1):.1%} of site executions")
    print(f"site targets relative to the link register $0 at the branch: =lr {tot['d0']}, lr+4 {tot['d4']}, lr+8 {tot['d8']}, "
          f"lr+12..64 {tot['dnear']}, other {tot['dother']}")
    print(f"per-context guard terms over site executions: irq_saved {flags['irq_saved']}, enabled pending event {flags['pending']} "
          f"(the harness delivers no interrupts: live pending events are not modelled)")
    miss = [((s, tg), n) for (s, tg), n in pairs.most_common() if tg not in cand.get(s, ())]
    print('top (site -> target) executions with the target NOT in the case list:')
    for (s, tg), n in miss[:15]:
        print(f'  0x{s:05X} -> 0x{tg:05X}: {n}  ({"registered entry" if tg in entries else "not a registered entry"}; '
              f'list has {len(cand.get(s, ()))})')
    hit = [((s, tg), n) for (s, tg), n in pairs.most_common() if tg in cand.get(s, ())]
    print('top executions with the target in the list:', ', '.join(f'0x{s:05X}->0x{tg:05X} {n}' for (s, tg), n in hit[:8]))
    if a.json:
        json.dump({'per_fixture': per, 'total': dict(tot), 'flags': dict(flags),
                   'miss': [[f'0x{s:05X}', f'0x{tg:05X}', n] for (s, tg), n in miss[:100]],
                   'hit': [[f'0x{s:05X}', f'0x{tg:05X}', n] for (s, tg), n in hit[:100]]}, open(a.json, 'w'), indent=1)


if __name__ == '__main__':
    main()
