r"""Private copy of the lifted chunk holding the job-list wait entry, with the spin-wait observer's hooks.

  spinobs_patch.py <generated chunk .cpp> <output .cpp>

Never edits generated/ in place. Three hooks, each marked /* spinobs_patch */, all calls into src/gt5p_spinobs.cpp:
  func_00C3503C  first statement: gt5p_spinobs_entry(ctx)    (wait entry; LR = guest caller, r3 = the wait object)
  func_00C3508C  first statement: gt5p_spinobs_busy_begin(ctx), plus a local iteration counter;
                 its single back edge `goto loc_00C350C0;` counts one iteration (a local increment, no call);
                 its exit label loc_00C35148: gt5p_spinobs_busy_end(iterations)
Refuses unless each insertion point occurs exactly once where expected. Prints the counts and the output's SHA-256.
"""
import hashlib
import re
import sys

MARK = '/* spinobs_patch */'
DECL = ('extern "C" void gt5p_spinobs_entry(ppu_context* ctx); extern "C" void gt5p_spinobs_busy_begin(ppu_context* ctx); '
        'extern "C" void gt5p_spinobs_busy_end(uint32_t iterations); ' + MARK + '\n')


def body(text, name):
    head = 'void %s(ppu_context* ctx) {\n' % name
    a = text.find(head)
    if a < 0 or text.find(head, a + 1) >= 0:
        sys.exit(f'{name}: definition not found exactly once')
    b = text.find('\n}\n', a)
    return a, a + len(head), b + 3


def main():
    src, out = sys.argv[1], sys.argv[2]
    raw = open(src, 'rb').read()
    text = raw.decode('utf-8', errors='surrogateescape')
    if MARK in text:
        sys.exit('input already patched')
    anchor = 'extern "C" void gt5p_spin_pause(uint32_t* n); /* spin_patch */\n'
    if text.count(anchor) != 1:
        sys.exit('spin_patch declaration not found exactly once (input not post-lift patched?)')
    text = text.replace(anchor, anchor + DECL)

    a, start, end = body(text, 'func_00C3503C')
    text = text[:start] + '        gt5p_spinobs_entry(ctx); ' + MARK + '\n' + text[start:]

    a, start, end = body(text, 'func_00C3508C')
    f = text[start:end]
    if f.count('loc_00C350C0:') != 1 or f.count('loc_00C35148:') != 1:
        sys.exit('func_00C3508C: loop or exit label not found exactly once')
    back = 'if (((ctx->cr >> 0) & 2)) goto loc_00C350C0;'
    if f.count('goto loc_00C350C0;') != 1 or f.count(back) != 1 or f.index(back) < f.index('loc_00C350C0:'):
        sys.exit('func_00C3508C: back edge not the single expected one')
    if 'g_trampoline_fn' in f or f.count('return;') != 1 or f.index('return;') < f.index('loc_00C35148:'):
        sys.exit('func_00C3508C: an exit that bypasses loc_00C35148')
    if 'gt5p_spin_pause' in f:
        sys.exit('func_00C3508C is spin-patched in this lift; the observer premise does not hold')
    f = f.replace(back, 'if (((ctx->cr >> 0) & 2)) { _so_it++; goto loc_00C350C0; } ' + MARK)
    f = f.replace('loc_00C35148:\n', 'loc_00C35148:\n        gt5p_spinobs_busy_end(_so_it); ' + MARK + '\n')
    f = '        uint32_t _so_it = 0; gt5p_spinobs_busy_begin(ctx); ' + MARK + '\n' + f
    text = text[:start] + f + text[end:]

    data = text.encode('utf-8', errors='surrogateescape')
    open(out, 'wb').write(data)
    print(f'hooks: {text.count(MARK)} marks; input {hashlib.sha256(raw).hexdigest().upper()} '
          f'output {hashlib.sha256(data).hexdigest().upper()}')


if __name__ == '__main__':
    main()
