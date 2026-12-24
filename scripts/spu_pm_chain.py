#!/usr/bin/env python3
"""Direct hand-over between the blocks of the WWS job manager (post-SPU-lift step, last).

The lifted manager (generated/spu_lifted/wwsjob) is about 210 small functions. Each names the next one in
g_spu_trampoline_fn and returns to a drain loop, which calls it: every block of every job costs a return, the
loop's checks and one hard-to-predict indirect call. The job bodies lost that long ago (chain_forward in
lift_spu_jobs.py); the manager kept it, because it is the code that takes the SPU's interrupts. At crowded Monza
its blocks and the drain loop together were about a tenth of the CPU time.

Here each transfer asks spu_pm_go() first. That says yes only when the drain loop would do nothing but call the
next block: no interrupt pending with interrupts on (so a delayed stall-and-notify still counts its steps there),
no lockstep, no stack reset, no trace of this context, not address 0. Then the next block is a guaranteed tail
call. A computed branch goes straight to spu_indirect_branch under the same conditions, if it is not the return
the pending call waits for and no interrupt return is due. Calls set drain_ret_pc (which only the interpreter
fallback reads) before the call and put the caller's back after it, as the drain loop's steps did.

GT5P_SPU_PM_CHAIN=0 takes the drain loop everywhere, as before; 3 follows a GT5P_AB test.

    python scripts/spu_pm_chain.py            # patch (idempotent)
    python scripts/spu_pm_chain.py --check    # report, change nothing; exit 1 if a file is not patched
    python scripts/spu_pm_chain.py --restore  # undo
"""
import re
import sys
from pathlib import Path

GEN = Path(__file__).resolve().parent.parent / "generated" / "spu_lifted"
MARK = "/* spu_pm_chain */"
BEGIN, END = "/* spu_pm_chain begin */", "/* spu_pm_chain end */"
HELPER = f"""{BEGIN}
extern volatile int g_gt5p_pm_chain;        /* gt5p_spu_native.c */
int gt5p_pm_chain_slow(int mode);
static inline int spu_pm_go(spu_context* ctx) {{
        const int m = g_gt5p_pm_chain;
        if (__builtin_expect((m != 1 && !gt5p_pm_chain_slow(m)) || !g_spu_fast || g_yz_lockstep_on || g_spu_tlc_fast <= 0 ||
                             g_spu_stack_reset_n || g_pm_flow_ctx == (void*)ctx || (ctx->pc & SPU_LS_MASK) == 0 ||
                             (ctx->int_enable && (ctx->event_status & ctx->event_mask)), 0)) return 0;
        ctx->steps++;
        return 1;
}}
static inline int spu_pm_go_ib(spu_context* ctx) {{
        return ctx->drain_ret_pc && ((ctx->pc ^ ctx->drain_ret_pc) & SPU_LS_MASK) != 0 && !ctx->irq_saved && spu_pm_go(ctx);
}}
{END}"""
XFER = re.compile(r"g_spu_trampoline_fn = (gt5p_wwsjob_spu_func_[0-9A-F]{8}); return; \}")
IB = re.compile(r"g_spu_trampoline_fn = spu_indirect_branch; return;")
CALL = re.compile(r"ctx->host_depth\+\+; (gt5p_\w+\(ctx\); )spu_drain_call\(ctx, (0x[0-9A-Fa-f]+)\); ctx->host_depth--;")
DIRECT = re.compile(r"gt5p_\w+\(ctx\); spu_drain_call\(")      # calls through a register (a job's body) stay as they are
P_XFER = re.compile(r"if \(spu_pm_go\(ctx\)\) \{ __attribute__\(\(musttail\)\) return gt5p_wwsjob_spu_func_[0-9A-F]{8}\(ctx\); \} ")
P_IB = re.compile(r"if \(spu_pm_go_ib\(ctx\)\) \{ __attribute__\(\(musttail\)\) return spu_indirect_branch\(ctx\); \} ")
P_CALL = re.compile(r"const uint32_t _pm_ret = ctx->drain_ret_pc; ctx->drain_ret_pc = 0x[0-9A-Fa-f]+; (.*?) ctx->drain_ret_pc = _pm_ret;")


def strip(text):
    text = re.sub(re.escape(BEGIN) + r".*?" + re.escape(END) + r"\n", "", text, flags=re.S)
    return P_CALL.sub(r"\1", P_IB.sub("", P_XFER.sub("", text)))


def patch(text):
    text = strip(text); n = [0, 0, 0]; out = []; first = None

    def xfer(m):
        n[0] += 1
        return f"if (spu_pm_go(ctx)) {{ __attribute__((musttail)) return {m[1]}(ctx); }} {m[0]}"

    def ib(m):
        n[1] += 1
        return f"if (spu_pm_go_ib(ctx)) {{ __attribute__((musttail)) return spu_indirect_branch(ctx); }} {m[0]}"

    def call(m):
        n[2] += 1
        return (f"const uint32_t _pm_ret = ctx->drain_ret_pc; ctx->drain_ret_pc = {m[2]}; ctx->host_depth++; {m[1]}"
                f"spu_drain_call(ctx, {m[2]}); ctx->host_depth--; ctx->drain_ret_pc = _pm_ret;")
    for l in text.split("\n"):
        if first is None and l.startswith("void gt5p_wwsjob_spu_func_") and l.rstrip().endswith("{"):
            first = len(out); out.append(HELPER)
        if "spu_drain_call(" in l:
            l = CALL.sub(call, l)
        elif first is not None:
            # "if (c) { pc; fn; return; }" and "{ pc; fn; return; }" only: the pc is set on the same line.
            if "ctx->pc =" in l and "spu_native_patch" not in l: l = IB.sub(ib, XFER.sub(xfer, l))
        out.append(l)
    return "\n".join(out), n


def main():
    mode = sys.argv[1] if len(sys.argv) > 1 else ""
    p = GEN / "wwsjob" / "spu_recomp.c"
    if not p.is_file():
        print(f"{p}: missing"); return 1
    text = p.read_text(encoding="utf-8")
    if mode == "--restore":
        new, what = strip(text), "restored"
    else:
        new, n = patch(text)
        left = len(XFER.findall(new)) - n[0]
        if n[0] < 200 or n[2] != len(DIRECT.findall(new)) or left:
            print(f"spu_pm_chain: unexpected source: {n} (transfers, computed, calls), {left} transfers left"); return 1
        what = f"{n[0]} transfers, {n[1]} computed branches, {n[2]} calls"
        if mode == "--check":
            print(f"spu_pm_chain: {what}: {'up to date' if new == text else 'NOT PATCHED'}"); return new != text
    if new != text:
        p.write_text(new, encoding="utf-8", newline="\n")
    print(f"spu_pm_chain: {what}{'' if new != text else ' (no change)'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
