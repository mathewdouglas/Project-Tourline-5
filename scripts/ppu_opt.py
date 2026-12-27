#!/usr/bin/env python3
"""Rewrite the lifted game code so the compiler can keep the game's registers in the PC's own (GT5_PPU_FAST).

    ppu_opt.py <generated folder> <output folder> [--natives ppu_natives.txt] [--jobs N] [--check-mfcr]

The lifter turns each PowerPC function into a C++ function whose every register is a field of ppu_context, and every
call goes out with all of them in memory. This step reads that text as it stands (no re-lift, and the pins of
src/native/ppu_natives.txt stay valid) and writes a copy in which

  * a function keeps the registers it uses in C locals. What it has to write back before a call, and read again after
    one, comes from looking at the whole game: which registers each function reads from its caller (ref), may change
    (mod), and what its callers read afterwards (retl). A call through a pointer follows the console's calling rules;
    the registers those rules say a function must preserve (r1, r2, r13-r31, f14-f31, v20-v31, cr2-cr4) are always
    written back before any call and any return, whatever the analysis says. A scratch register is only handed on where
    the code really reads it: a rule that says "an argument, maybe" stops at the call before (might, below);
  * the overflow flag, which every comparison copies and nothing in the game sets, is gone (no_so);
  * a comparison whose only reader is the branch after it becomes a C comparison, and condition fields nobody reads
    are not written;
  * tail calls are tail calls ([[clang::musttail]]), so nothing has to be drained after a call;
  * loads, stores, reservations and calls through pointers are those of the runtime's ppu_fast.h;
  * the functions a race keeps busy (ppu_hot.txt, made by ppu_hot_list.py) lie next to each other in the program.

Left as the lifter wrote them (only their memory accesses change): the functions setjmp_patch.py worked on, the game's
setjmp and longjmp, and any function with a line this script does not know. A hook or wrap of ppu_natives.txt is put in
here, with scripts/ppu_native_patch.py's text: its function counts as one that may read and change everything. `leaf` lines are not used: this step does the same for every function.

Output: one ppu_recomp_NNN.cpp for each lifted file, ppu_recomp_table.cpp and ppu_recomp.h, written only when their
text changed. The text is checked against the original by wip_v0102/deck1221/ppub: every function of the game run in
both forms from the same random state, registers, memory, calls and their arguments compared. (A scratch register that
holds a leftover of an earlier call gets the same value in both before the next one: mkab.py there.)
"""
import collections
import hashlib
import importlib.util
import multiprocessing as mp
import os
import re
import struct
import sys
import time

GP,FP,VR,CRB,XER,CTR=0,32,64,96,104,105
G_=lambda *r: sum(1<<x for x in r)
NVG=G_(1,2,13,*range(14,32)); NVF=G_(*[FP+i for i in range(14,32)]); NVV=G_(*[VR+i for i in range(20,32)]); NVC=G_(CRB+2,CRB+3,CRB+4)
NV=NVG|NVF|NVV|NVC
CRALL=G_(*[CRB+i for i in range(8)])
ALL=(1<<106)-1
LOCAL=ALL&~CRALL            # what lives in C locals: gpr fpr vr xer ctr (cr stays in ctx, dead writes dropped)
# a bctrl's callee reads its arguments and whatever it must preserve; r0/f0/v0,v1,v14-19 and CR0,1,5-7 are dead there
ARGV=G_(*[VR+i for i in range(2,14)])
# Two kinds of "read later". A line that names a register reads it. Three things only MIGHT need one:
#   * a call whose callee can't be known (bctrl, firmware) may read any argument register;
#   * a callee reads an argument register its caller did not set (a function with a variable number of arguments stores
#     them all);
#   * mfcr r12 at the top of a function saves the whole condition register, of which only cr2-cr4 are its caller's.
# Such a read is noted in a second copy of the mask, S bits up, and ends at the nearest call before it that may change
# the register: after that one it held a leftover on the console too. Other reads don't end there: they come from the
# code, not from a rule.
S=128
ARGS=G_(*range(5,11))|G_(*[FP+i for i in range(5,14)])|ARGV&~(1<<VR+2)
CRV=CRALL&~NVC
def might(m): return m&(RETB|NV)|(m&~(RETB|NV))<<S
def passed(m): return m&~ARGS|(m&ARGS)<<S
def both(m): return (m|m>>S)&ALL
def rules(so):
    """The masks of a call. so: XER's overflow summary is kept (see no_so), so XER goes in and out of every function; else
    XER is only the carry, which no call hands over."""
    global RETB,RETM,INDREF,INDKEEP,HLEREF,INDREF2,HLEREF2
    x=1<<XER if so else 0
    RETB=G_(3,4,FP+1,FP+2,FP+3,FP+4,VR+2)|x     # returned by the ABI
    RETM=G_(3,FP+1,VR+2)|x                      # always; the others when any call through a pointer is followed by a read
    INDREF=(G_(*range(1,32))|G_(*[FP+i for i in range(1,32)])|ARGV|NVV|NVC|x|1<<CTR)
    INDKEEP=RETB|NV                  # everything else is dead after a call through a pointer (checked over the whole game)
    # firmware calls and lv2 syscalls take their arguments in r3-r12 and f1-f13 and keep the non-volatile registers
    HLEREF=(G_(*range(1,32))|G_(*[FP+i for i in range(1,32)])|ARGV|NVV|NVC|x)
    INDREF2,HLEREF2=might(INDREF)|1<<CTR,might(HLEREF)
rules(False)
# XER's overflow summary (SO) goes into every compare, and only addo, mtxer and the like could set it: this game has
# none, so it is 0 for good and XER is nothing but the carry.
SO0=[(' | ((ctx->xer >> 31) & 1u)',''),(' _c |= (uint32_t)((ctx->xer >> 31) & 1u);',''),(' | ((ctx->xer >> 31) << 28)',''),('ctx->xer = (ctx->xer & ~(1u << 29)) | ','ctx->xer = '),
     ('*xer = (*xer & ~(1u << 29)) | ','*xer = ')]
XEROK=re.compile(r'ctx->xer = (?=\()|\(ctx->xer >> 29\) & 1|\bppc_sra[wd]\(&ctx->xer, ')
def no_so(s):
    """The text without SO, or None when some line does more with XER than the carry."""
    for a,b in SO0: s=s.replace(a,b)
    return None if any('ctx->xer' in XEROK.sub('',l) for l in s.split('\n') if 'ctx->xer' in l) else s
HLE=re.compile(r'^ps3_hle_call\((?:0x[0-9A-Fa-f]+|\d+)u?, ctx\); return;(?:\s*/\*.*\*/)?$')
SYS=re.compile(r'^lv2_syscall\(ctx\);$')
REG=re.compile(r'(&?)ctx->(gpr|fpr|vr)\[(\d+)\]|ctx->(xer|ctr|cr)\b')
LAB=re.compile(r'^loc_([0-9A-F]+):$')
GO=re.compile(r'^goto loc_([0-9A-F]+);$')
IFGO=re.compile(r'^if \((.*)\) goto loc_([0-9A-F]+);$')
TAIL=re.compile(r'^\{ g_trampoline_fn = \(void\(\*\)\(void\*\)\)func_([0-9A-F]{8}); return; \}$')
IFTAIL=re.compile(r'^if \((.*)\) \{ g_trampoline_fn = \(void\(\*\)\(void\*\)\)func_([0-9A-F]{8}); return; \}$')
IFRET=re.compile(r'^if \((.*)\) return;$')
CALL=re.compile(r'^ctx->lr = (0x[0-9A-F]+); func_([0-9A-F]{8})\(ctx\); DRAIN_TRAMPOLINE\(ctx\);$')
ICALL=re.compile(r'^ctx->lr = (0x[0-9A-F]+); ps3_indirect_call\(ctx\); DRAIN_TRAMPOLINE\(ctx\);$')
CMP=re.compile(r'^\{ (int64_t|uint64_t|double) a = (.*?); \1 b = (.*?); uint32_t cr_val = (?:\(\(a < b\) \? 8 : \(a > b\) \? 4 : 2\)(?: \| \(\(ctx->xer >> 31\) & 1u\))?|\(a < b\) \? 8 : \(a > b\) \? 4 : 2|\(a != a \|\| b != b\) \? 1 : \(a < b\) \? 8 : \(a > b\) \? 4 : 2); ctx->cr = \(ctx->cr & ~\(0xFu << (\d+)\)\) \| \(cr_val << \4\); \}$')
SC=re.compile(r'^(\{ uint64_t ea = .*?; int _sc = .*?; )ctx->cr = \(ctx->cr & ~\(0xFu << 28\)\) \| \(_sc \? \(2u << 28\) : 0u\)( \| \(\(ctx->xer >> 31\) << 28\))?;(.*)$')
CRUSE=re.compile(r'\(\(ctx->cr >> (\d+)\) & 1\)')
FREE=re.compile(r'\bctx\b(?!->)')
CS=re.compile(r'^uint64_t _cs_(\d+) = ctx->gpr\[(\d+)\];$')
CSV=re.compile(r'^uint64_t _cs_(\d+) = (vm_read64\(.*\));$')
CSR=re.compile(r'^ctx->gpr\[(\d+)\] = _cs_(\d+);$')
R1=re.compile(r'^ctx->gpr\[1\] = ctx->gpr\[1\] \+ \(int64_t\)\((-?0x[0-9A-F]+)\);$')
R1P=re.compile(r'ctx->gpr\[1\] \+= (-?0x[0-9A-F]+);$')
_eff={}
def bit(m):
    k=m[2]
    if k: return (GP if k=='gpr' else FP if k=='fpr' else VR)+int(m[3])
    return {'xer':XER,'ctr':CTR,'cr':-1}[m[4]]
def crmask(l):
    """(use, full def) of CR fields of a line that names ctx->cr."""
    use=d=0
    t=l
    for m in CRUSE.finditer(l): use|=1<<(CRB+7-int(m[1])//4)
    t=CRUSE.sub('',t)
    m=re.search(r'ctx->cr = \(ctx->cr & ~\(0xFu << \(?(\d+)(?: - (\d+))?\)?\)\) \| (.*)$',t)
    if m:
        s=int(m[1])-(int(m[2]) if m[2] else 0)
        if m[2] is None: d|=1<<(CRB+7-s//4)
        rest=m[3]
        t=t[:m.start()]+rest
        if m[2] is not None: return use|CRALL,0   # single-bit logic: leave it alone
    else:
        m=re.search(r'ctx->cr = \(ctx->cr & (~?)(0x[0-9A-Fa-f]+)u?\) \| (.*)$',t)
        if m:
            k=int(m[2],16); k=(~k if m[1] else k)&0xffffffff      # kept bits
            for f in range(8):
                if not (k>>(28-4*f))&0xf: d|=1<<(CRB+f)
            t=t[:m.start()]+m[3]
    m=re.search(r'ctx->cr & (0x[0-9A-Fa-f]+)',t)
    if m:
        k=int(m[1],16)
        for f in range(8):
            if (k>>(28-4*f))&0xf: use|=1<<(CRB+f)
        t=t.replace(m[0],'')
    if 'ctx->cr' in re.sub(r'ctx->cr\w','',t) and re.search(r'ctx->cr\b',t): use|=CRALL
    return use,d
XZ=re.compile(r'^\{ uint64_t\* d ?= ?\(uint64_t\*\)&ctx->vr\[(\d+)\]; uint64_t\* a ?= ?\(uint64_t\*\)&ctx->vr\[(\d+)\]; uint64_t\* b ?= ?\(uint64_t\*\)&ctx->vr\[\2\]; d\[0\] ?= ?a\[0\] ?\^ ?b\[0\]; d\[1\] ?= ?a\[1\] ?\^ ?b\[1\]; \}$')
VD=re.compile(r'(?:vmx_(?:vmaddfp|vnmsubfp|vaddfp|vsubfp|vperm|vsldoi|lvlx|lvrx|vmaxfp|vminfp|vrefp|vrsqrtefp|vslw|vcmpeqfp|vcmpgtfp|vcmpgefp)\(|vm_raw_ld16\(|for \(int i = 0; i < 16; i\+\+\) \(\(uint8_t\*\)|\* ?d ?= ?\(uint(?:32|64)_t\*\)|memset\(|ppu_vst[fu]4\(|ppu_vperm\(|ppu_lv[lr]x\(|ppu_lvsl\()$')
VD0=re.compile(r'(?:vm_raw_ld16\(|memset\()$')
VW=re.compile(r'vmx_\w+\($')
VX=re.compile(r'(?:vmx_\w+|ppu_vperm)\([^()]*, $')
VMR=re.compile(r', [^;]*, 16\);')     # after memcpy(&vr: all 16 bytes are written
VS=re.compile(r'(?:vm_raw_st16\(ea, |memcpy\(vm_base \+ \(uint32_t\)ea, |ppu_vld[fu]4\(|\(const uint8_t\*\)|\* ?[abc] ?= ?\(uint(?:32|64)_t\*\)|uint32_t val = \(\(uint32_t\*\))$')
WR=re.compile(r'^\s*(=(?!=)|\+=|-=|\|=|&=|\^=)')
def eff(l):
    """(use, def, maywrite): registers a plain line reads, surely writes, may write."""
    e=_eff.get(l)
    if e is not None: return e
    u=d=w=0
    if 'ctx->cr' in l:
        if l=='ctx->gpr[12] = ctx->cr;': u|=NVC|CRV<<S
        else: cu,cd=crmask(l); u|=cu; d|=cd; w|=cd
    cond=l.startswith('if (') or ' if (' in l
    seen=0; dpos={}
    zx=XZ.match(l)      # vxor v,x,x: zero, x is not read
    if zx: r=(u,d|1<<(VR+int(zx[1])),w|1<<(VR+int(zx[1]))); _eff[l]=r; return r
    for m in REG.finditer(l):
        b=bit(m)
        if b<0: continue
        B=1<<b
        if d&B and b in dpos and ';' in l[dpos[b]:m.start()] and not WR.match(l[m.end():]): continue
        if m[2]=='vr':
            pre=l[:m.start()]
            if VD.search(pre) or pre.endswith('memcpy(') and VMR.match(l[m.end():]):
                if VD0.search(pre): dpos[b]=m.end()
                d|=B; w|=B
            elif VS.search(pre) or VX.search(pre): u|=B
            elif VW.search(pre): w|=B; u|=B
            else: u|=B; w|=B
            continue
        if m[1] or (m[4] and l[m.start()-1:m.start()]=='&'):
            pre=l[:m.start()]
            # address taken: memcpy's destination (8 bytes) and vector destinations are writes
            if m[2]=='fpr' and pre.endswith('memcpy(') and re.match(r', &\w+, 8\)',l[m.end():]): d|=B; w|=B
            elif m[2]=='fpr' and re.search(r'memcpy\(&\w+, $',pre): u|=B
            elif b==XER and not RETB>>XER&1: d|=B; w|=B        # ppc_sraw(&ctx->xer: the carry is all there is
            else: u|=B; w|=B
        else:
            k=WR.match(l[m.end():])
            if l[m.start()-2:m.start()] in('--','++'): u|=B; w|=B; d|=B
            elif k:
                w|=B
                if k[1]!='=': u|=B
                if not cond:
                    if not d&B: dpos[b]=m.end()
                    d|=B
            else: u|=B
        seen|=B
    e=_eff[l]=(u,d&~0,w)
    return e
class Fn:
    __slots__=('a','lines','blocks','opaque','wr','first','file','raw')
P,GOTO,COND,CTAIL,TL,CRET,RET,KALL,IC,OPQ,ITAIL,HL,SY,SW=range(14)
SWT=re.compile(r'^switch \(\(uint32_t\)ctx->ctr\) \{ (.*) default: ps3_indirect_(?:call|tail)\(ctx\); return; \}(?: return;)?$')
SWC=re.compile(r'case (0x[0-9A-Fa-f]+)u: ?(?:goto loc_([0-9A-F]+);|\{ g_trampoline_fn = \(void\(\*\)\(void\*\)\)func_([0-9A-F]{8}); return; \})\s*')
def swparse(l):
    m=SWT.match(l)
    if not m: return None
    r=[]; pos=0; b=m[1].rstrip()+' '
    for c in SWC.finditer(b):
        if c.start()!=pos: return None
        pos=c.end(); r.append((c[1],c[2],int(c[3],16) if c[3] else None))
    return r if pos==len(b) and r else None
HLEMOD=ALL&~NVG&~NVF&~NVV
def parse(a,lines,opaque=False):
    f=Fn(); f.a=a; f.opaque=opaque
    lines=[x.strip() for x in lines]
    # leading _cs_ copies stay first
    f.lines=lines
    n=len(lines); blocks=[]; lab={}; start=0
    def close(i,kind,arg=None):  # block is lines[start:i], terminator line index i or None
        nonlocal start
        blocks.append([start,i,kind,arg,None]); 
    i=0
    while i<n:
        l=lines[i]
        m=LAB.match(l)
        if m:
            if i>start: blocks.append([start,i,P,None,None])
            start=i; lab[m[1]]=len(blocks); 
            i+=1; continue
        k=None
        c0=l[:3]
        if c0=='ctx' and l.startswith('ctx->lr = 0x'):
            m=CALL.match(l)
            if m: k=(KALL,int(m[2],16))
            elif ICALL.match(l): k=(IC,None)
            elif FREE.search(l): k=(OPQ,None)
        elif c0=='got':
            m=GO.match(l)
            if m: k=(GOTO,m[1])
        elif c0=='if ':
            m=IFGO.match(l)
            if m: k=(COND,m[2])
            else:
                m=IFTAIL.match(l)
                if m: k=(CTAIL,int(m[2],16))
                elif IFRET.match(l): k=(CRET,None)
                elif 'return;' in l: f.opaque=True    # leaves on a condition this script does not follow
                elif FREE.search(l): k=(OPQ,None)
        elif l=='return;': k=(RET,None)
        elif c0=='swi':
            r=swparse(l)
            if r: k=(SW,r)
        elif c0=='ps3' and HLE.match(l): k=(HL,None)
        elif c0=='lv2' and SYS.match(l): k=(SY,None)
        elif c0=='{ g':
            m=TAIL.match(l)
            if m: k=(TL,int(m[1],16))
        if k is None and FREE.search(l): k=(ITAIL,None) if l.endswith('return;') or 'return;' in l else (OPQ,None)
        elif k is None and ('return;' in l or 'goto ' in l): k=(ITAIL,None) if 'goto' not in l else (OPQ,'goto')
        if k:
            blocks.append([start,i,k[0],k[1],None]); start=i+1
        i+=1
    if start<n: blocks.append([start,n,P,None,None])
    f.blocks=blocks
    nb=len(blocks)
    f.first=lab
    for b,B in enumerate(blocks):
        k=B[2]; nx=(b+1,) if b+1<nb else ()
        if k in (P,KALL,IC,CRET,CTAIL,OPQ,SY): B[4]=nx
        elif k==GOTO: B[4]=(lab[B[3]],) if B[3] in lab else None
        elif k==COND: B[4]=(nx+(lab[B[3]],)) if B[3] in lab else None
        elif k==SW:
            B[4]=None if any(x[1] and x[1] not in lab for x in B[3]) else tuple(dict.fromkeys(lab[x[1]] for x in B[3] if x[1]))
        else: B[4]=()
        if B[4] is None: f.opaque=True; B[4]=()
    if any(b[2]==OPQ and b[3]=='goto' for b in blocks): f.opaque=True
    return f
# ---------------------------------------------------------------- CR: compares become locals
def crpass(f):
    """Branches on a field every reaching compare of which is of one kind test that compare's operands. Dead CR writes
    are dropped later, in emit(). Returns the locals to declare."""
    L=f.lines; B=f.blocks; nb=len(B)
    if not any('ctx->cr' in l for l in L): return []
    # kind per field: 0 unvisited, else string; '?' unknown
    ent=[None]*nb; ent[0]=('?',)*8
    info={}
    def xfer(st,b,rec=None):
        s=list(st); a,z,k,arg,_=B[b]
        rng=range(a,min(z+1,len(L))) if k!=P else range(a,z)
        for i in rng:
            l=L[i]
            if 'ctx->cr' in l:
                if rec is not None and '((ctx->cr >> ' in l: rec[i]=tuple(s)
                m=CMP.match(l)
                if m: s[7-int(m[4])//4]=m[1][0]; continue
                m=SC.match(l)
                if m: s[0]='q'; continue
                u,d=crmask(l)
                if re.search(r'ctx->cr = ',l):
                    if d:
                        for x in range(8):
                            if d>>(CRB+x)&1: s[x]='?'
                    else: s=['?']*8
        if k in (KALL,IC,OPQ,SY): s=['?']*8
        return tuple(s)
    work=[0]
    while work:
        b=work.pop(); o=xfer(ent[b],b)
        for t in B[b][4]:
            e=ent[t]
            n=o if e is None else tuple(x if x==y else '?' for x,y in zip(e,o))
            if n!=e: ent[t]=n; work.append(t)
    rec={}
    for b in range(nb):
        if ent[b] is not None: xfer(ent[b],b,rec)
    used=set()
    for i,s in rec.items():
        def sub(m):
            n=int(m[1]); fld=7-n//4; k=s[fld]; bt=n&3
            if k=='?' : return m[0]
            v='c%s%d'%(k,fld)
            if k=='q':
                if bt==1: used.add((k,fld)); return '(%s)'%v
                if bt in(2,3): return '(0)'
                return m[0]
            if bt==0:
                if k!='d': return m[0]
                used.add((k,fld)); return '(%sa != %sa || %sb != %sb)'%(v,v,v,v)
            used.add((k,fld))
            return '(%sa %s %sb)'%(v,{3:'<',2:'>',1:'=='}[bt],v)
        L[i]=CRUSE.sub(sub,L[i])
    dec=[]
    T={'i':'int64_t','u':'uint64_t','d':'double'}
    for k,fl in sorted(used): dec.append('int cq%d;'%fl if k=='q' else '%s c%s%da, c%s%db;'%(T[k],k,fl,k,fl))
    f.raw=used
    return dec

# ---------------------------------------------------------------- effects of blocks
def blockeff(f):
    """per block: (use, def, wr) of its lines (terminator's condition included)"""
    out=[]
    for a,z,k,arg,_ in f.blocks:
        u=d=w=0
        for i in range(a,z if k==P else z+1):
            if k in(KALL,IC,OPQ,ITAIL,HL,SY) and i==z: break
            l=f.lines[i]
            if 'ctx->' not in l: continue
            x,y,q=eff(l); u|=x&~(d|d<<S); d|=y; w|=q
        out.append((u,d,w))
    return out
class Prog: pass
BAD=-10**9
def events(f,csok):
    """per block, in order: (registers that may change, known restores of the entry value, change of r1 or None)"""
    out=[]; L=f.lines
    for s,z,k,arg,_ in f.blocks:
        ev=[]; ch=0; kill=0; dl=0
        for i in range(s,z if k==P else z+1):
            if k in(KALL,IC,OPQ,ITAIL,HL,SY) and i==z: break
            l=L[i]
            if 'ctx->' not in l: continue
            w=eff(l)[2]
            if not w: continue
            if w&2:
                m=R1.match(l) or R1P.search(l)
                if m and dl!=BAD: dl+=int(m[1],16)
                else: dl=BAD
                w&=~2
            m=CSR.match(l)
            if m and m[1]==m[2] and csok>>int(m[1])&1:
                b=1<<int(m[1]); kill|=b; ch&=~b; continue
            ch|=w; kill&=~w
        out.append((ch,kill,dl))
    return out
class Sum:
    """What the whole-program part needs of one function: no text."""
    __slots__=('opaque','blocks','be','ev','hook')
def summary(f):
    r=Sum(); r.opaque=f.opaque; r.blocks=[(b[2],b[3],b[4]) for b in f.blocks]; r.be=blockeff(f); r.hook=False
    k=0
    for l in f.lines[:40]:
        if l.startswith('uint64_t _cs_'):
            m=CS.match(l)
            if m and m[1]==m[2]: k|=1<<int(m[1])
        else: break
    r.ev=events(f,k)
    return r
def live_(B,e,p,ref,exitset,mod):
    """Registers read later, at the top of each block (both kinds). B: (kind, argument, successors) per block. A jump
    into another function needs what that one reads and what this one's caller reads. (Not what the target returns to
    all who jump there: thousands of functions end in the game's few shared epilogues.)"""
    nb=len(B); lin=[0]*nb; W=list(range(nb)); inw=[True]*nb
    while W:
        b=W.pop(); inw[b]=False; k,arg,suc=B[b]; o=0
        for t in suc: o|=lin[t]
        if k==KALL: o=o&~(mod.get(arg,ALL)<<S)|passed(ref.get(arg,ALL))
        elif k==IC: o=INDREF2|(o&INDKEEP)
        elif k==OPQ: o=might(ALL)
        elif k==ITAIL: o=might(ALL)|exitset
        elif k==HL: o=HLEREF2|exitset
        elif k==SY: o=o&~(HLEMOD<<S)|HLEREF2
        elif k==RET: o=exitset
        elif k==CRET: o|=exitset
        elif k in(TL,CTAIL): o|=ref.get(arg,ALL)|exitset
        elif k==SW:
            o|=INDREF2|exitset
            for x in arg:
                if x[2] is not None: o|=ref.get(x[2],ALL)
        u,d,w=e[b]; n=u|(o&~(d|d<<S))
        if n!=lin[b]:
            lin[b]=n
            for x in p[b]:
                if not inw[x]: inw[x]=True; W.append(x)
    return lin
def analyse(F,log=print,raw=()):
    """F: {addr: Sum}. Fills ref, mod, retl (see the head of the file)."""
    Pz=Prog(); be={a:f.be for a,f in F.items()}
    ref={a:(might(ALL) if f.opaque or f.hook else 0) for a,f in F.items()}      # ordinary functions to their callers
    mod={a:(ALL if f.opaque or f.hook else 0) for a,f in F.items()}
    callers=collections.defaultdict(set)
    for a,f in F.items():
        for b in f.blocks:
            if b[0] in(KALL,CTAIL,TL): callers[b[1]].add(a)
            elif b[0]==SW:
                for x in b[1]:
                    if x[2] is not None: callers[x[2]].add(a)
    preds={}
    for a,f in F.items():
        p=[[] for _ in f.blocks]
        for i,b in enumerate(f.blocks):
            for t in b[2]: p[t].append(i)
        preds[a]=p
    Pz.preds=preds
    # MOD: registers whose value at an exit may differ from the entry value. Non-volatile ones proven restored drop out.
    r1d={a:0 for a in F}     # exit delta of r1 (optimistic 0..), None = unknown
    RD={}                    # exit delta, absent = not known yet
    def modrun(a):
        f=F[a]; nb=len(f.blocks); EV=f.ev
        ent=[None]*nb; ent[0]=(0,0)       # (changed mask, r1 delta)
        ex=None; res=0; W=[0]
        while W:
            b=W.pop(); ch,dl=ent[b]; k,arg,suc=f.blocks[b]
            c_,k_,d_=EV[b]
            ch=ch&~k_|c_; dl=BAD if dl==BAD or d_==BAD else dl+d_
            def exit_(c,d):
                nonlocal res,ex
                res|=c
                if ex is None: ex=d
                elif ex!=d: ex=BAD
            if k==KALL:
                g=arg
                if g in F:
                    if g in RD or F[g].opaque:
                        ch|=mod[g]&~2; dl= BAD if F[g].opaque or RD[g]==BAD or dl==BAD else dl+RD[g]
                    else: ch|=mod[g]&~2; suc=()      # callee not evaluated yet: come back
                else: ch=ALL; dl=BAD
            elif k==IC: ch|=INDMOD; dl=dl if not (INDMOD&2) else BAD
            elif k==OPQ: ch=ALL; dl=BAD
            elif k==ITAIL: exit_(ALL,BAD)
            elif k==HL: exit_(ch|HLEMOD,dl)
            elif k==SY: ch|=HLEMOD
            elif k in(RET,CRET): exit_(ch,dl)
            if k==SW: exit_(ALL,BAD)      # the default case leaves for an unknown function
            if k in(TL,CTAIL):
                g=arg
                if g not in F or F[g].opaque: exit_(ALL,BAD)
                elif g in RD: exit_(ch|mod[g]&~2, BAD if dl==BAD or RD[g]==BAD else dl+RD[g])
                else: res|=ch|mod[g]&~2
            for t in suc:
                e=ent[t]
                n=(ch,dl) if e is None else (e[0]|ch, e[1] if e[1]==dl else BAD)
                if n!=e: ent[t]=n; W.append(t)
        return res,ex
    INDMOD=ALL&~2            # r1 comes back from a bctrl (checked below)
    t0=time.time(); q=collections.deque(F); inq=set(F); it=0
    while q:
        a=q.popleft(); inq.discard(a); f=F[a]
        if f.opaque: continue
        if f.hook:                       # the wrapper leaves r1 where the function inside does
            d=RD.get(a|1)
            if d is not None and RD.get(a)!=d:
                RD[a]=d; q.extend(c for c in callers[a] if c not in inq); inq.update(callers[a])
            continue
        it+=1; m,d=modrun(a)
        if d is not None and d==-10**9: m|=2
        elif d: m|=2
        ch=False
        if m|mod[a]!=mod[a]: mod[a]|=m; ch=True
        if d is not None and RD.get(a,None)!=d:
            if a in RD and RD[a]!=d: d=-10**9; mod[a]|=2
            if RD.get(a)!=d: RD[a]=d; ch=True
        if ch:
            for c in ((a&~1,) if a&1 else callers[a]):
                if c not in inq: q.append(c); inq.add(c)
    log('mod: %d runs %.1f s'%(it,time.time()-t0))
    Pz.mod=mod; Pz.RD=RD
    # REF: upward exposed reads
    def live(a,exitset): return live_(F[a].blocks,be[a],preds[a],ref,exitset,mod)
    t0=time.time(); q=collections.deque(F); inq=set(F); it=0
    while q:
        a=q.popleft(); inq.discard(a)
        if F[a].opaque or F[a].hook: continue
        it+=1; r=live(a,0)[0]
        if r!=ref[a]:
            ref[a]=r
            for c in callers[a]:
                if c not in inq: q.append(c); inq.add(c)
    log('ref: %d runs %.1f s'%(it,time.time()-t0)); Pz.ref=ref
    # RETLIVE: what callers read of a function's registers after it returned
    # a hook's own function (address | 1): what a function returns, and what the callers of the hooked one read
    retl={a:(ALL if a in raw else RETB|NV if F[a].hook or a&1 else RETM|NV) for a in F}
    indret=RETM|NV
    t0=time.time(); it=0; q=collections.deque(F); inq=set(F)
    odd=collections.Counter(); inds=0
    while q or inds&RETB&~indret:
        if not q:                 # any function may be the one that call reached
            indret|=inds&RETB
            for a in F: retl[a]|=indret
            q.extend(F); inq.update(F)
        a=q.popleft(); inq.discard(a)
        if F[a].hook and a|1 in F and retl[a]&~retl[a|1]:
            retl[a|1]|=retl[a]; q.append(a|1); inq.add(a|1)
        if F[a].opaque or F[a].hook: continue
        it+=1; f=F[a]; lin=live(a,retl[a])
        for b,bl in enumerate(f.blocks):
            k=bl[0]
            if k==KALL or k==IC:
                o=0
                for t in bl[2]: o|=lin[t]
                if k==IC: inds|=o&ALL; continue
                g=bl[1]
                if g in F and o&~retl[g]&ALL:
                    x=o&~retl[g]&(mod[g]|0)      # only what the callee may have changed matters
                    if x:
                        odd[x]+=1; retl[g]|=x
                        if g not in inq: q.append(g); inq.add(g)
            elif k in(TL,CTAIL,SW):
                for g in ([x[2] for x in bl[1] if x[2] is not None] if k==SW else [bl[1]]):
                    if g in F and retl[a]&~retl[g]:
                        retl[g]|=retl[a]
                        if g not in inq: q.append(g); inq.add(g)
    log('retlive: %d runs %.1f s, odd %d, returned: %s, after bctrl beyond ABI: %s'%(it,time.time()-t0,sum(odd.values()),names(indret&~NV),names(inds&~(RETB|NV))))
    Pz.retl=retl; Pz.inds=inds
    return Pz
def names(m):
    r=[]
    for i in range(106):
        if m>>i&1: r.append('r%d'%i if i<32 else 'f%d'%(i-32) if i<64 else 'v%d'%(i-64) if i<96 else 'cr%d'%(i-96) if i<104 else {104:'xer',105:'ctr'}[i])
    return ' '.join(r)

RN=re.compile(r'ctx->(gpr|fpr|vr)\[(\d+)\]|ctx->(xer|ctr)\b')
def nm(b): return '_r%d'%b if b<32 else '_f%d'%(b-32) if b<64 else '_v%d'%(b-64) if b<96 else '_xer' if b==XER else '_ctr'
def cx(b): return 'ctx->gpr[%d]'%b if b<32 else 'ctx->fpr[%d]'%(b-32) if b<64 else 'ctx->vr[%d]'%(b-64) if b<96 else 'ctx->xer' if b==XER else 'ctx->ctr'
def ty(b): return 'uint64_t' if b<32 or b==CTR else 'double' if b<64 else VT if b<96 else 'uint32_t'
def bits(m):
    while m:
        x=m&-m; yield x.bit_length()-1; m^=x
_ren={}
VT='alignas(16) ppu_vr'
def ren(l):
    r=_ren.get(l)
    if r is None:
        z=XZ.match(l)
        if z: r=_ren[l]='memset(&_v%s, 0, 16);'%z[1]; return r
        r=_ren[l]=RN.sub(lambda m: ({'gpr':'_r','fpr':'_f','vr':'_v'}[m[1]]+m[2]) if m[1] else '_'+m[3],l)
    return r
def flush(m): return ' '.join('%s = %s;'%(cx(b),nm(b)) for b in bits(m))
def fetch(m): return ' '.join('%s = %s;'%(nm(b),cx(b)) for b in bits(m))
def emit(f,Z,crdec,tail=True):
    """New body lines of f."""
    a=f.a; B=f.blocks; nb=len(B); L=f.lines; e=blockeff(f); mod=Z.mod
    ref=collections.defaultdict(lambda:ALL,((b[3],both(Z.ref[b[3]])) for b in B if b[2]==KALL and b[3] in Z.ref))
    p=[[] for _ in B]
    for i,b in enumerate(B):
        for t in b[4]: p[t].append(i)
    fin=f.wr  # crpass result: locals to declare
    # may-dirty: local differs from ctx
    din=[None]*nb; din[0]=0; W=[0]; dex=[0]*nb
    while W:
        b=W.pop(); k=B[b][2]; d=(din[b]|e[b][2])&LOCAL; dex[b]=d
        if k==KALL: g=B[b][3]; o=d&~(ref.get(g,ALL)|NV|mod.get(g,ALL))
        elif k==IC: o=0
        elif k==OPQ: o=0
        elif k==SY: o=d&~(HLEREF|HLEMOD)
        else: o=d
        for t in B[b][4]:
            n=o if din[t] is None else din[t]|o
            if n!=din[t]: din[t]=n; W.append(t)
    for b in range(nb):
        if din[b] is None: din[b]=0; dex[b]=e[b][2]&LOCAL
    retl=Z.retl[a]; livein={}                   # livein: what a jump into another function needs, see live_
    for b in B:
        for t in [b[3]] if b[2] in(TL,CTAIL) else [y[2] for y in b[3]] if b[2]==SW else ():
            if t in Z.ref: livein[t]=both(Z.ref[t])|retl
    full=live_([(b[2],b[3],b[4]) for b in B],e,p,Z.ref,retl,mod)
    lin=[0]*nb; fl=[0]*nb; W=list(range(nb)); inw=[True]*nb
    while W:
        b=W.pop(); inw[b]=False; s,z,k,arg,suc=B[b]; o=0; fo=0
        for t in suc: o|=lin[t]; fo|=full[t]
        D=dex[b]
        if k==KALL:
            m=mod.get(arg,ALL); x=D&(ref.get(arg,ALL)|NV|(m&(o|fo))); fl[b]=x; o=x|(o&~m)
        elif k==IC: x=D&(INDREF|NV); fl[b]=x; o=x                # every register may come back changed
        elif k==OPQ: fl[b]=D; o=D
        elif k==SY: x=D&(HLEREF|NV|(HLEMOD&(o|fo))); fl[b]=x; o=x|(o&~HLEMOD)
        elif k==HL: x=D&(HLEREF|NV|retl); fl[b]=x; o=x
        elif k==ITAIL: fl[b]=D; o=D
        elif k in(RET,CRET): x=D&(retl|NV); fl[b]=x; o|=x
        elif k in(TL,CTAIL): x=D&(livein.get(arg,ALL)|NV); fl[b]=x; o|=x
        elif k==SW:
            fl[b]=D; o|=D                # a target outside the table: everything is written back
        u,d,w=e[b]; n=(u&LOCAL)|(o&~d)
        if n!=lin[b]:
            lin[b]=n
            for x in p[b]:
                if not inw[x]: inw[x]=True; W.append(x)
    # CR: a field write nothing reads is dropped
    crl=full
    used=set(f.raw) if f.raw else set()
    allr=0; out=[]
    for b in range(nb): allr|=e[b][0]|e[b][2]|lin[b]
    lab={}
    for x,i in f.first.items(): lab.setdefault(i,x)
    for b in range(nb):
        s,z,k,arg,suc=B[b]
        # CR liveness inside the block, backwards
        o=0
        for t in suc: o|=both(crl[t])
        if k==KALL: o|=ref.get(arg,ALL)
        elif k==IC: o|=INDREF
        elif k in(OPQ,ITAIL): o=ALL
        elif k==HL: o|=HLEREF|retl
        elif k==SY: o|=HLEREF
        elif k==RET: o=retl
        elif k==CRET: o|=retl
        elif k in(TL,CTAIL): o|=livein.get(arg,ALL)
        elif k==SW:
            o|=INDREF|retl
            for y in arg:
                if y[2] is not None: o|=livein.get(y[2],ALL)
        end=z if k in(P,KALL,IC,OPQ,ITAIL,HL,SY) else z+1
        new=[]
        if end==z+1:
            x,y,q=eff(L[z]); o=both(x)|(o&~y)
        for i in range(z-1,s-1,-1):
            l=L[i]
            if 'ctx->' in l:
                x,y,q=eff(l); x=both(x)
                if 'ctx->cr = ' in l:
                    m=CMP.match(l)
                    if m:
                        fld=7-int(m[4])//4; k0=m[1][0]; keep=o>>(CRB+fld)&1; o=x|(o&~y)
                        r=''
                        if (k0,fld) in used: r='c%s%da = %s; c%s%db = %s;'%(k0,fld,ren(m[2]),k0,fld,ren(m[3]))
                        if keep: r+=(' ' if r else '')+ren(l)
                        if r: new.append(r)
                        continue
                    m=SC.match(l)
                    if m:
                        keep=o>>CRB&1; o=x|(o&~y); r=ren(m[1])
                        if ('q',0) in used: r+='cq0 = _sc; '
                        if keep: r+='ctx->cr = (ctx->cr & ~(0xFu << 28)) | (_sc ? (2u << 28) : 0u)%s;'%ren(m[2] or '')
                        new.append(r+ren(m[3])); continue
                    if y and not (q&~CRALL) and not (y&o) and l.count('ctx->cr = ')==1 and l.startswith('ctx->cr = '): 
                        continue
                o=x|(o&~y); new.append(ren(l))
            else: new.append(l)
        new.reverse(); out+=new
        F_=flush(fl[b])
        t=L[z] if k!=P else ''
        if k==P: pass
        elif k==GOTO:
            if suc[0]<=b: out.append('PPU_BACK;')
            out.append(t)
        elif k==COND:
            if any(x<=b for x in suc): out.append('PPU_BACK;')
            out.append(ren(t))
        elif k==SW:
            if any(x<=b for x in suc) or any(y[2] is not None and y[2]<=a for y in arg): out.append('PPU_BACK;')
            r='switch ((uint32_t)_ctr) { '
            for v,g,h_ in arg:
                r+='case %su: '%v+('goto loc_%s; '%g if g else '{ %s [[clang::musttail]] return func_%08X(ctx); } '%(flush(dex[b]&(livein.get(h_,ALL)|NV)),h_))
            out.append(r+'default: { %s PPU_ITAIL(ctx); } }'%flush(dex[b]))
        elif k in(KALL,IC,SY,OPQ):
            if F_: out.append(F_)
            out.append(t.replace(' DRAIN_TRAMPOLINE(ctx);','') if tail else t)
            m={KALL:mod.get(arg,ALL),IC:ALL,SY:HLEMOD,OPQ:ALL}[k]; ln=0
            for q in suc: ln|=lin[q]
            r=fetch(m&ln&LOCAL)
            if r: out.append(r)
        elif k==RET:
            if F_: out.append(F_)
            out.append(t)
        elif k in(HL,ITAIL):
            if F_: out.append(F_)
            out.append(t)
        elif k==CRET: out.append('if (%s) { %s return; }'%(ren(IFRET.match(t)[1]),F_))
        elif k==TL:
            if arg<=a: out.append('PPU_BACK;')
            if F_: out.append(F_)
            out.append('[[clang::musttail]] return func_%08X(ctx);'%arg)
        elif k==CTAIL: out.append(('PPU_BACK; ' if arg<=a else '')+'if (%s) { %s [[clang::musttail]] return func_%08X(ctx); }'%(ren(IFTAIL.match(t)[1]),F_,arg))
    # entry
    h=[]; ld=lin[0]&LOCAL
    # the _cs_ copies come first in the body and are declarations: they stay on top
    for b in bits(allr&LOCAL):
        h.append('%s %s%s;'%(ty(b),nm(b),' = '+cx(b) if ld>>b&1 else ''))
    return h+list(crdec or [])+out

# ---------------------------------------------------------------- files
HERE = os.path.dirname(os.path.abspath(__file__))
FUNC = re.compile(r'^void func_([0-9A-F]{8})(_lifted)?\(ppu_context\* ctx\) \{\n    PPU_MM_SNAP\n(.*?)^\}', re.M | re.S)
JMP = re.compile(r'setjmp|longjmp|\bgt5p_\w+\(|\bg_gt5_patch_')
HEAD = re.compile(r'^(void (?:gt5p_orig_)?func_[0-9A-F]{8}\(ppu_context\* ctx\)(?: |\n)\{\n)', re.M)
CRTEST = re.compile(r'\(\(ctx->cr >> (0|4|8|12|16|20|24|28)\) & ([1248])\)')
NAMED = re.compile(r'\bfunc_([0-9A-F]{8})\b')


def script(name):
    spec = importlib.util.spec_from_file_location(name, os.path.join(HERE, name + ".py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


class Busy:
    """The functions a race keeps busy (ppu_hot.txt, made by ppu_hot_list.py from a profile): lines of `words hash group`.

    A function is told by its machine code, without what moves from one version of the game to the next (branch
    distances and offsets into the table of contents), so one list serves every version."""

    def __init__(self, gdir):
        self.seg, self.want, self.words = [], {}, set()
        try:
            for l in open(os.path.join(HERE, "ppu_hot.txt"), encoding="ascii"):
                if l.strip() and l[0] != "#":
                    n, h, g = l.split()
                    self.want[int(n), h] = g
                    self.words.add(int(n))
        except (OSError, ValueError):
            self.want = {}
        try:
            d = open(os.path.join(gdir, "..", "input", "EBOOT.elf"), "rb").read()
            ph, k = struct.unpack_from(">Q", d, 32)[0], struct.unpack_from(">H", d, 56)[0]
            for i in range(k):
                t, fl, off, va, _, size = struct.unpack_from(">IIQQQQ", d, ph + 56 * i)
                if t == 1 and fl & 1:
                    self.seg.append((va, d[off:off + size]))
        except (OSError, struct.error):
            self.want = {}

    def code(self, a, end):
        for va, d in self.seg:
            if va <= a < end <= va + len(d):
                return struct.unpack_from(">%dI" % ((end - a) // 4), d, a - va)
        return ()

    @staticmethod
    def key(w):
        out = []
        for x in w:
            op = x >> 26
            if op == 18:
                x &= 0xFC000003
            elif op == 16:
                x &= 0xFFFF0003
            elif x & 0x1F0000 == 0x20000 and (op in (14, 15) or 32 <= op < 56):
                x &= 0xFFFF0000
            elif x & 0x1F0000 == 0x20000 and op in (58, 62):
                x &= 0xFFFF0003
            out.append(x)
        return hashlib.blake2b(struct.pack(">%dI" % len(out), *out), digest_size=6).hexdigest()

    def find(self, starts):
        """{address: group} of these functions (sorted starts; the last one's end is not known: left out). Code that
        the game has many copies of (a few words, mostly) says nothing about which one is busy: left out too."""
        r = collections.defaultdict(list)
        if self.want:
            for a, b in zip(starts, starts[1:]):
                if (b - a) // 4 in self.words:
                    k = ((b - a) // 4, self.key(self.code(a, b)))
                    if k in self.want:
                        r[k].append(a)
        return {a: self.want[k] for k, v in r.items() if len(v) <= 8 for a in v}


def read_file(path, natives, jumps, so):
    """(text with its hooks in, {key: Fn}, the hooked addresses). A hooked function's own text has key address | 1."""
    s = open(path, encoding="latin-1", newline="").read()
    if "\r\n" in s:
        s = s.replace("\r\n", "\n")
    s = HEAD.sub(r'\1    PPU_MM_SNAP\n', s)       # each function takes its own copy of the base (header())
    s = s.replace('ctx->cr=(ctx->cr & ~(0xFu<<4))|(c6<<4);', 'ctx->cr = (ctx->cr & ~(0xFu << 4)) | (c6 << 4);')
    # a branch on a condition bit: this lifter masks the field, the rest of this script knows the bit's own shift
    s = CRTEST.sub(lambda m: '((ctx->cr >> %d) & 1)' % (int(m[1]) + {'1': 0, '2': 1, '4': 2, '8': 3}[m[2]]), s)
    if not so:
        s = no_so(s)
        if s is None:
            return None, {}, [], set()
    fs, hooked, raw, end = {}, [], set(), 0
    for m in FUNC.finditer(s):
        a = int(m[1], 16)
        f = parse(a, m[3].split("\n")[:-1], a in jumps or bool(JMP.search(m[3])))
        f.raw = None
        f.wr = crpass(f) if not f.opaque else []
        if m[2]:
            hooked.append(a)
            a |= 1
        fs[a] = f
        # What code this script does not follow reads after a call is not known: its callees hand everything back.
        for t in (s[end:m.start()], m[3] if f.opaque else ""):
            raw |= {int(x, 16) for x in NAMED.findall(t)}
        end = m.end()
    raw |= {int(x, 16) for x in NAMED.findall(s[end:])}
    return s, fs, hooked, raw


# The runtime publishes the game's drawing progress when the game reads one word (the reference value, PPU_POLL_EA), so
# a 32-bit load has to compare its address with it. That word is 8 bytes into the structure the game gets a pointer to:
# a load through the stack (r1) or the table of contents (r2), or at another distance than 0 or 8, is never that one.
# (If one were, it would still read the right value, only without publishing the next.)
POLL = re.compile(r'\bvm_read32\((\(?(?:_r|ctx->gpr\[)(\d+)\]? \+ (-?0x[0-9A-Fa-f]+|-?\d+)?)')


def no_poll(m):
    return 'vm_read32_np(' + m[1] if m[2] in ('1', '2') or (m[3] and int(m[3], 0) not in (0, 8)) else m[0]


PLAIN = [   # what changes in every line of text, rewritten functions and others alike
    (re.compile(r'(\S+) = vm_read32\(ea\); ctx->reserve_addr = \(uint32_t\)ea; ctx->reserve_value = \1;'), r'\1 = ppu_lwarx(ctx, &_mm, ea);'),
    (re.compile(r'(\S+) = vm_read64\(ea\); ctx->reserve_addr = \(uint32_t\)ea; ctx->reserve_value = \1;'), r'\1 = ppu_ldarx(ctx, &_mm, ea);'),
    (re.compile(r'&& ppu_stwcx32\(ea, \(uint32_t\)ctx->reserve_value, '), '&& ppu_sc32(ctx, (uint32_t)ea, '),
    (re.compile(r'&& ppu_stdcx64\(ea, (?:\(uint64_t\))?ctx->reserve_value, '), '&& ppu_sc64(ctx, (uint32_t)ea, '),
    (re.compile(r'(ctx->lr = 0x[0-9A-F]+; )ps3_indirect_call\(ctx\);'), r'\1ppu_icall(ctx);'),
    (POLL, no_poll),
    # vector and byte-reversed accesses: through the function's own copy of the base, a quadword in one piece
    (re.compile(r'\bvm_raw_(ld|st)16\('), r'ppu_\g<1>16(&_mm, '),
    (re.compile(r'\bea &= ~3ULL; memset\((&[^,;]+), 0, 16\); \{ uint32_t _e = VM_RAW_LD\(uint32_t, ea\); memcpy\(\(uint8_t\*\)\1 \+ \(ea & 15\), &_e, 4\); \} \}'),
     r'ea &= ~3ULL; ppu_lvewx(&_mm, \1, ea); }'),
    (re.compile(r'\bVM_RAW_(LD|ST)\('), r'PPU_RAW_\1('),
    (re.compile(r'(\bvmx_lv[lr]x\(&[^,;]+, )vm_base \+ '), r'\1_mm.vb + '),
    (re.compile(r'\bmemset\(vm_base \+ \(uint32_t\)ea, 0, 128\);'), 'memset(_mm.vb + (uint32_t)ea, 0, 128);'),
    (re.compile(r'uint32_t sh = \(uint32_t\)\(ea & 0xF\); uint8_t\* m = vm_base \+ \(uint32_t\)\(ea & ~0xFULL\); const uint8_t\* s = \(const uint8_t\*\)(&[^;]+); '
                r'for \(uint32_t i = 0; i < 16u - sh; i\+\+\) m\[sh \+ i\] = s\[i\];'), r'ppu_stvlx(&_mm, ea, \1);'),
    (re.compile(r'uint32_t sh = \(uint32_t\)\(ea & 0xF\); uint8_t\* m = vm_base \+ \(uint32_t\)\(ea & ~0xFULL\); const uint8_t\* s = \(const uint8_t\*\)(&[^;]+); '
                r'for \(uint32_t i = 16u - sh; i < 16u; i\+\+\) m\[i - \(16u - sh\)\] = s\[i\];'), r'ppu_stvrx(&_mm, ea, \1);'),
    (re.compile(r'\bps3_indirect_(?:call|tail)\(ctx\); return; \}(?: return;)?'), 'PPU_ITAIL(ctx); }'),
    (re.compile(r'^(\s*)ps3_indirect_tail\(ctx\); return;', re.M), r'\1PPU_ITAIL(ctx);'),
    (re.compile(r'\bvm_base \+ (?=\(uint32_t\))'), '_mm.vb + '),
    (re.compile(r'\{ g_trampoline_fn = \(void\(\*\)\(void\*\)\)(func_[0-9A-F]{8}); return; \}'), r'{ [[clang::musttail]] return \1(ctx); }'),
    (re.compile(r'^((?:static |extern )?(?:"C" )?void \w*func_[0-9A-F]{8}\w*)\(ppu_context\* ctx\)(?= ?\{|$)', re.M),
     r'\1(ppu_context* __restrict __attribute__((noescape)) ctx)'),
    (re.compile(r'^((?:static |extern )?(?:"C" )?void \w*func_[0-9A-F]{8}\w*)\(ppu_context\* ctx\);', re.M),
     r'\1(ppu_context* __attribute__((noescape)) ctx);'),
]
# setjmp comes back twice and longjmp never does, and neither is handed ctx: the compiler must not take the two promises
# above (nobody else sees ctx) in a function that calls them. The same for the declarations of these functions (header).
JUMPS = re.compile(r'\bsetjmp\(|\bgt5p_jmp_\w+\(|\bgt5p_orig_func_|\bgt5p_eh_\w+\(')
DEFS = re.compile(r'^(void (?:gt5p_orig_)?func_[0-9A-F]{8}\w*)\(ppu_context\* __restrict __attribute__\(\(noescape\)\) ctx\)(\s*\{\n.*?^\})', re.M | re.S)
BODY = re.compile(r'^void func_([0-9A-F]{8})(?:_lifted)?\(ppu_context\*[^;{]*\{$', re.M)
STOP = re.compile(r'g_trampoline_fn = |ps3_indirect_tail\(ctx\)|ctx->cr=|&& ppu_st[wd]cx|reserve_addr = \(uint32_t\)')


# The scalar floating point helpers the lifter writes into every file give way to the runtime's ppu_fp.h: the same bits
# with one NaN check in place of three, and a rounding to single that is part of the operation. PPU_OPT_FP=0: as lifted.
FPHELP = re.compile(r'^static inline double ppu_fp_quiet\(double x\)\n.*?^static inline double ppu_frsp\(double b\)\n\{\n.*?^\}\n', re.M | re.S)
FPSINGLE = re.compile(r'\bppu_fp_single\((ppu_f(?:add|sub|mul|div|madd_core))\(([^()]*)\)\)')


def scalar_fp(path, s):
    if os.environ.get("PPU_OPT_FP") == "0":
        return s
    s, n = FPHELP.subn('#include "ppu_fp.h"\n', s)
    if n != 1 and "ppu_fp_single(" in s:
        raise SystemExit("ppu_opt: %s: the lifter's floating point helpers are not where they were" % os.path.basename(path))
    return FPSINGLE.sub(r'\1s(\2)', s)


def write_file(path, s, fs, Z, strict, jumps, busy):
    def sub(m):
        f = fs.get(int(m[1], 16) | (1 if m[2] else 0))
        if f is None or f.opaque:
            return m[0]
        return "void func_%s%s(ppu_context* ctx) {\n    PPU_MM_SNAP\n" % (m[1], m[2] or "") + \
            "".join((l if l.endswith(":") else "        " + l) + "\n" for l in emit(f, Z, f.wr)) + "}"
    s = FUNC.sub(sub, s)
    s = s.replace(": return; }", ": return; }")
    i = s.find("#define DRAIN_TRAMPOLINE(ctx) do {")
    if i >= 0:
        s = s[:i] + "#define DRAIN_TRAMPOLINE(ctx) ((void)0)\n" + s[s.index("} while(0)", i) + 10:]
    for r, to in PLAIN:
        s = r.sub(to, s)
    for a in jumps:      # the game's own setjmp and longjmp
        s = s.replace("void func_%08X(ppu_context* __restrict __attribute__((noescape)) ctx)" % a, "void func_%08X(ppu_context* ctx)" % a)
    if JUMPS.search(s):
        s = DEFS.sub(lambda m: "%s(ppu_context* ctx)%s" % (m[1], m[2]) if JUMPS.search(m[0]) else m[0], s)
        s = re.sub(r"^(extern .*\bgt5p_orig_func_[0-9A-F]{8})\(ppu_context\* __attribute__\(\(noescape\)\) ctx\);", r"\1(ppu_context* ctx);", s, flags=re.M)
    if strict:       # for the comparison only: a copy of the condition register with the fields a caller may rely on
        s = s.replace("ctx->gpr[12] = ctx->cr;", "ctx->gpr[12] = ctx->cr & 0x00FFF000u;").replace("_r12 = ctx->cr;", "_r12 = ctx->cr & 0x00FFF000u;")
    s = BODY.sub(lambda m: "PPU_HOT(%s) %s" % (busy[int(m[1], 16)], m[0]) if int(m[1], 16) in busy else m[0], s)
    if "const func_entry function_table[] = {" in s:
        s += "\n/* ppu_opt.py: says at start-up that this is the rewritten code (ppu_fast_abi.h) */\n" \
             "namespace { struct PpuFastText { PpuFastText() { ppu_fast_text(PPU_POLL_EA); } } s_ppu_fast_text; }\n"
    s = scalar_fp(path, s)
    m = STOP.search(s)
    if m:
        raise SystemExit("ppu_opt: %s: a form this script does not know: %s" % (os.path.basename(path), s[m.start():m.start() + 120]))
    return put(path, s)


def put(path, s):
    """Written only when changed, whole: the build leaves the object of an unchanged file alone."""
    try:
        with open(path, encoding="latin-1", newline="") as f:
            if f.read() == s:
                return 0
    except OSError:
        pass
    with open(path + ".tmp", "w", encoding="latin-1", newline="") as f:
        f.write(s)
    os.replace(path + ".tmp", path)
    return 1


def worker(conn, files, out, natives, jumps, strict, so):
    try:
        rules(so)
        mine = []
        sums, hooks, calls_jumps, raw, vscr = {}, [], set(), set(), False
        for p in files:
            s, fs, h, w = read_file(p, natives, jumps, so)
            if s is None:                # the overflow summary counts here: all start again, keeping it
                conn.send(None)
                return
            mine.append((p, s, fs))
            calls_jumps |= {int(m[1], 16) for m in re.finditer(r"\bgt5p_orig_func_([0-9A-F]{8})", s)}
            # write_file keeps the plain ctx in these (guest_eh_patch.py's catch and rethrow sites, too), so must the header
            for m in re.finditer(r"^void func_([0-9A-F]{8})\(ppu_context\* ctx\)\s*\{\n.*?^\}", s, re.M | re.S):
                if JUMPS.search(m[0]):
                    calls_jumps.add(int(m[1], 16))
            hooks += h
            raw |= w
            vscr = vscr or "ctx->vscr = " in s
            for a, f in fs.items():
                sums[a] = summary(f)
        _eff.clear()
        conn.send((sums, hooks, calls_jumps, vscr, raw))
        del sums
        Z = Prog()
        Z.ref, Z.mod, Z.retl, busy = conn.recv()
        n = 0
        while mine:
            p, s, fs = mine.pop()
            n += write_file(os.path.join(out, os.path.basename(p)), s, fs, Z, strict, jumps, busy)
        conn.send(n)
    except BaseException as e:
        import traceback
        conn.send("ppu_opt: %s\n%s" % (e, traceback.format_exc()))


def got(conn):
    r = conn.recv()
    if isinstance(r, str):
        raise SystemExit(r)
    return r


def header(gdir, out, jumps, vscr):
    s = open(os.path.join(gdir, "ppu_recomp.h"), encoding="latin-1", newline="").read().replace("\r\n", "\n")
    i = s.find("/* Syscall handler */")
    if i < 0 or "ppu_mm" in s:
        raise SystemExit("ppu_opt: ppu_recomp.h is not the lifter's this script was written for")
    # lwsync, isync and eieio need no instruction on a PC, only a word to the compiler. Through <atomic> they were a real
    # call wherever the compiler did not think a function busy enough. sync keeps the one that waits for the stores.
    if "#ifndef PPU_FENCE" not in s:
        raise SystemExit("ppu_opt: ppu_recomp.h has no PPU_FENCE to replace")
    s = s.replace("#ifndef PPU_FENCE", "#define PPU_FENCE(o) PPU_FENCE_##o\n#define PPU_FENCE_acquire __atomic_thread_fence(__ATOMIC_ACQUIRE)\n"
                  "#define PPU_FENCE_release __atomic_thread_fence(__ATOMIC_RELEASE)\n#define PPU_FENCE_acq_rel __atomic_thread_fence(__ATOMIC_ACQ_REL)\n"
                  "#define PPU_FENCE_seq_cst std::atomic_thread_fence(std::memory_order_seq_cst)\n#include <atomic>\n#ifndef PPU_FENCE", 1)
    i = s.index("/* Syscall handler */")
    nj = "" if vscr else "#define VMX_NJ 0u   /* this game never sets the vector unit's mode */\n"
    acc = "".join("#define vm_read%d(a) vm_read%d_mm(&_mm, a)\n#define vm_write%d(a, v) vm_write%d_mm(&_mm, a, v)\n" % (n, n, n, n) for n in (8, 16, 32, 64))
    s = s[:i] + nj + '#ifdef __cplusplus\nextern "C"\n#endif\nextern uint8_t* vm_base;\n#include "ppu_fast.h"   /* guest memory of the rewritten code (scripts/ppu_opt.py) */\n' \
        "#define PPU_MM_SNAP const ppu_mm _mm = ppu_mm_take(); (void)_mm;\n" + acc + "\n" + s[i:]
    s = re.sub(r"^(void func_([0-9A-F]{8}))\(ppu_context\* ctx\);",
               lambda m: m[0] if int(m[2], 16) in jumps else m[1] + "(ppu_context* __attribute__((noescape)) ctx);", s, flags=re.M)
    return put(os.path.join(out, "ppu_recomp.h"), s)


def as_lifted(gdir, out, natives):
    """The game code as the lifter wrote it, hooks in: what is built when this step meets something it does not know."""
    for f in sorted(os.listdir(gdir)):
        if re.fullmatch(r"ppu_recomp(_\d+|_table)?\.(cpp|h)", f):
            s = open(os.path.join(gdir, f), encoding="latin-1", newline="").read().replace("\r\n", "\n")
            if natives and re.fullmatch(r"ppu_recomp_\d+\.cpp", f):
                s = script("ppu_native_patch").hook_text(s, os.path.join(gdir, f), natives)
            put(os.path.join(out, f), s)


def main():
    a = sys.argv[1:]
    opt = {"--natives": "", "--jobs": "0"}
    pos = []
    strict = "--check-mfcr" in a
    a = [x for x in a if x != "--check-mfcr"]
    while a:
        x = a.pop(0)
        if x in opt:
            opt[x] = a.pop(0)
        else:
            pos.append(x)
    if len(pos) != 2:
        sys.exit(__doc__)
    gdir, out = pos
    os.makedirs(out, exist_ok=True)
    natives = os.path.abspath(opt["--natives"]) if opt["--natives"] else ""
    try:
        rewrite(gdir, out, natives, int(opt["--jobs"]), strict)
    except (Exception, SystemExit) as e:
        if strict or not os.environ.get("PPU_OPT_FALLBACK"):
            raise                       # a silent fallback would ship the slow build unnoticed
        for p in mp.active_children():
            p.terminate()
            p.join()                    # gone before the files are written again
        print("[ppu-opt] %s\n[ppu-opt] The game code is built as it was lifted: everything works, only slower. "
              "Please report this line." % (e or type(e).__name__))
        as_lifted(gdir, out, natives)


def rewrite(gdir, out, natives, jobs, strict, so=False):
    t0 = time.time()
    rules(so)
    files = [os.path.join(gdir, f) for f in sorted(os.listdir(gdir)) if re.fullmatch(r"ppu_recomp_\d+\.cpp", f)]
    if not files:
        raise SystemExit("ppu_opt: no lifted files in " + gdir)
    n = jobs or min(8, max(1, (os.cpu_count() or 2) - 1))
    n = min(n, len(files))
    files.sort(key=lambda p: -os.path.getsize(p))
    share = [files[i::n] for i in range(n)]
    jumps = set()                       # filled in from what setjmp_patch.py renamed and guest_eh_patch.py patched
    procs = []
    for sh in share:
        here, there = mp.Pipe()
        p = mp.Process(target=worker, args=(there, sh, out, natives, jumps, strict, so), daemon=True)
        p.start()
        there.close()
        procs.append((p, here))
    F, hooks, vscr = {}, [], False
    first = [got(c) for p, c in procs]
    if None in first:
        for p, c in procs:
            p.terminate()
            p.join()
        return rewrite(gdir, out, natives, jobs, strict, True)
    raw = set()
    for sums, h, j, v, w in first:
        raw |= w
        vscr = vscr or v
        jumps = jumps | j
        F.update(sums)
        hooks += h
    for a in hooks:                      # the wrapper with the old name
        w = Sum()
        w.opaque, w.hook, w.blocks, w.be, w.ev = False, True, [(RET, None, ())], [(0, 0, 0)], [(0, 0, 0)]
        F[a] = w
    t1 = time.time()
    lines = []
    if os.environ.get("PPU_OPT_CHECK_ABI"):     # the log's "after bctrl beyond ABI" without what `raw` adds
        raw = set()
    Z = analyse(F, lines.append, raw)
    if os.environ.get("PPU_OPT_DUMP"):          # for scripts/test/ppu_opt_check.py
        import pickle
        with open(os.environ["PPU_OPT_DUMP"], "wb") as f:
            pickle.dump({"ref": Z.ref, "mod": Z.mod, "retl": Z.retl, "opaque": {a for a, x in F.items() if x.opaque}}, f)
    t2 = time.time()
    know = Busy(gdir)
    busy = know.find(sorted({a & ~1 for a in F}))
    for p, c in procs:
        c.send((Z.ref, Z.mod, Z.retl, busy))
    changed = sum(got(c) for p, c in procs) + header(gdir, out, jumps, vscr)
    for p, c in procs:
        p.join()
    print("[ppu-opt] %d functions (%d as lifted, %d hooked) in %d files, %d changed: %.0f s (read %.0f, whole game %.0f, write %.0f; %d processes)"
          % (len(F) - len(hooks), sum(f.opaque for f in F.values()), len(hooks), len(files), changed, time.time() - t0, t1 - t0, t2 - t1,
             time.time() - t2, n))
    print("[ppu-opt] %d functions a race keeps busy placed side by side (%d on the list)" % (len(busy), len(know.want)))
    if os.environ.get("PPU_OPT_LOG"):
        print("\n".join(lines))


if __name__ == "__main__":
    main()
