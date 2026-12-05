"""Check the target's real private wait loops and the reversible post-lift transformation."""
from pathlib import Path
import os, re, subprocess, sys, tempfile
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import spin_patch
import target
# Per executable: the loop that reads progress rows inline, and the progress
# check the other loops call. Measured; never carried across executables.
SHAPES={'BCUS98114-v104':('00D1B930','func_00D1AB10(ctx)'),
        'BCUS98114-v211':('00B99648','func_00B98828(ctx)')}
assert target.NAME in SHAPES, 'select GT5P_TARGET=' + ' or '.join(SHAPES)
inline_func,check_call=SHAPES[target.NAME]
for func_s,label_s in target.TARGET['spin_waits']:
 func,label=f'{int(func_s,16):08X}',f'{int(label_s,16):08X}'
 path,text,start,end=spin_patch.find_function(func)
 body=spin_patch.unpatch_body(text[start:end])
 patched,n=spin_patch.patch_body(body,func,label)
 assert n==1, (func,'unexpected wait back-edge count',n)
 assert spin_patch.unpatch_body(patched)==body
 loop=body[body.index('loc_'+label+':'):body.index('goto loc_'+label+';')]
 # No guest memory stores, atomics or time/service calls on the waiting path.
 assert not re.search(r'vm_write|ppu_stwcx|func_00C32230|ps3_indirect_call',loop),func
 if func!=inline_func: assert check_call in loop,func
 else: assert 'PPU_FENCE(acq_rel)' in loop and loop.count('vm_read16')==7
 print(f'{func} -> {label}: one read-only progress-wait back edge; patch/restore exact')

if target.NAME == 'BCUS98114-v211':
    # This title's job-list wait already sleeps on both retry paths. Keep
    # those guest waits, including the lock/unlock path, out of spin_patch.py.
    def lifted_body(func):
        _, text, start, end = spin_patch.find_function(func)
        return text[start:end]

    wait = lifted_body('00AA85F0')
    assert spin_patch.MARK not in wait
    assert wait.count('func_00AA8528(ctx)') == 2
    assert wait.count('ctx->gpr[3] = (int64_t)(int32_t)(0x64);') == 2
    for link in ('00AA8670', '00AA8678'):
        assert f'ctx->lr = 0x{link}; func_00AA7D18(ctx)' in wait
    assert 'ctx->gpr[11] = (int64_t)(int32_t)(0x8D);' in lifted_body('00AA7D18')  # sys_timer_usleep
    print('00AA85F0: both native guest retry paths retain sys_timer_usleep(100)')

root=Path(__file__).resolve().parents[2]
runtime=Path(os.environ.get('PS3RECOMP_DIR',root.parent/'ps3recomp-tourline5')).resolve()
folder=Path(tempfile.mkdtemp(prefix='spin-pause-',dir=root/'scratch'))
batch=folder/'build.cmd'
batch.write_text('@echo off\nset "PATH=C:\\Program Files (x86)\\Microsoft Visual Studio\\Installer;%PATH%"\n'
 + 'call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul\n'
 + '"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /O2 /MD /EHsc /D_CRT_SECURE_NO_WARNINGS '
 + f'/I"{runtime}/include" /Fo"{folder}/" /Fe"{folder}/test.exe" "{root}/scripts/test/spin_pause.cpp"\n')
subprocess.run(['cmd','/c',str(batch)],check=True)
for mode in ('0','1','default'):
 env=os.environ.copy();env.pop('GT5P_SPIN_YIELD',None);env.pop('GT5P_SPIN_SLEEP_US',None)
 if mode!='default':env['GT5P_SPIN_YIELD']=mode
 subprocess.run([str(folder/'test.exe'),'0' if mode=='0' else '1'],env=env,check=True,timeout=10)
