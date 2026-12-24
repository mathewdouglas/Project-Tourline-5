/* Page changes and 60 fps screens (src/gt5p_guest_timing.cpp) with made-up game memory and functions. No game needed:
 *   clang-cl /nologo /std:c++20 /EHsc /I src /I <runtime>/runtime/ppu /I <runtime>/include
 *            scripts/test/guest_timing_pages.cpp /Fe:<tmp>.exe */
#define GT5P_GUEST_TIMING_ADDRS 0x20000u, 0, 0, 0, 0x101u, 0x102u, 0x103u, 0x104u, 0x105u, 0x106u, 0x107u, 0x108u, 0x109u, 0x10Au, 0, \
    0x200u, 0x201u, 0x300u, 0x301u, 0u, 0u, 0u, 0u, 0x2B0u, 0x30000u
#include "../../src/gt5p_guest_timing.cpp"

static int s_bad;
#define CHECK(x) do { const bool ok = (x); printf("%s %s\n", ok ? "ok  " : "FAIL", #x); if (!ok) s_bad++; } while (0)

enum { kApp = 0x21000, kCtx = 0x40000, kN = 0x41000, kTr = 0x42000, kOut = 0x43000, kIn = 0x44000, kOther = 0x45000 };
static int s_race, s_set = -1; static bool s_done; static float s_seen;
static uint32_t s_found, s_vblank_saw;

static void nothing(ppu_context*) {}
static void step(ppu_context* c) { s_seen = rdf(rd32((uint32_t)c->gpr[4] + 0x14) + 0x2B0); c->gpr[3] = s_done; }
static void set_two(ppu_context*) { wr32(kApp + 0x1C, 2); }
static void set_one(ppu_context*) { wr32(kApp + 0x1C, 1); }
static void (*s_setter)(ppu_context*) = set_two;
static void setter(ppu_context* c) { s_setter(c); }
static void draw(ppu_context*)                  /* sets the number only when s_set says so; a vblank falls into it */
{
    s_found = rd32(kApp + 0x1C);
    if (s_set > 0) wr32(kApp + 0x1C, (uint32_t)s_set);
    gt5p_timing_vblank();
    s_vblank_saw = rd32(kApp + 0x1C);
}

extern "C" {
const gt5p_timing_fn_entry function_table[] = {
    { 0x101, nothing, "" }, { 0x102, nothing, "" }, { 0x103, nothing, "" }, { 0x104, nothing, "" }, { 0x105, nothing, "" },
    { 0x106, nothing, "" }, { 0x107, nothing, "" }, { 0x108, nothing, "" }, { 0x109, nothing, "" }, { 0x10A, nothing, "" },
    { 0x200, setter, "" }, { 0x201, draw, "" }, { 0x300, step, "" }, { 0x301, step, "" } };
const uint64_t function_table_count = sizeof function_table / sizeof function_table[0];
PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
uint8_t* vm_base;
volatile LONG g_gt5p_frames;
uint64_t (*ps3_usleep_len_hook)(void*, uint64_t);
int gt5p_patches_in_race(void) { return s_race; }
int rsx_d3d12_backend_slow_pipelines(void) { return 0; }
}
bool gt5p_autodetail_on(void) { return true; }
static Fn s_hook[0x400];
extern "C" void ppu_register_function(uint64_t a, void (*f)(ppu_context*)) { s_hook[a] = f; }

static bool run(int fn, uint32_t self)
{
    static ppu_context c;
    c.gpr[3] = self; c.gpr[4] = kCtx;
    s_hook[fn](&c);
    return (c.gpr[3] & 0xFF) != 0;
}

int main()
{
    vm_base = (uint8_t*)VirtualAlloc(nullptr, 0x100000000ull, MEM_RESERVE, PAGE_NOACCESS);
    VirtualAlloc(vm_base + 0x10000, 0x80000, MEM_COMMIT, PAGE_READWRITE);
    wr32(0x20000, kApp); wr32(kApp + 0x1C, 1);
    wr32(kCtx + 0x14, kN); wrf(kN + 0x2B0, 0.016f);
    wr32(kN + 0x188, 0x90000000);                 /* a word that looks like an object, in memory that is not there */
    wr32(kN + 0x18C, kOther);                     /* an object of another class */
    wr32(kN + 0x1D0, kTr); wr32(kTr, 0x30000);
    wr32(kTr + 0x20, kOut); wr32(kTr + 0x24, kIn);
    const uint32_t kDraw = 0x50000, kTr2 = 0x51000, kOut2 = 0x52000, kIn2 = 0x53000;     /* 01.04: in a drawing context */
    wr32(kN + 0x1FC, kDraw); wr32(kDraw + 0x1CC, kTr2); wr32(kTr2, 0x30000); wr32(kTr2 + 0x20, kOut2); wr32(kTr2 + 0x24, kIn2);
    gt5p_guest_timing_install();
    CHECK(s_hook[0x300] && s_hook[0x301] && s_hook[0x200] && s_hook[0x201]);

    puts("-- pages");
    run(0x300, kOther);  CHECK(s_seen == 0.016f && s_places == 2);
    CHECK(!run(0x300, kOut) && s_seen == 0.032f && rdf(kN + 0x2B0) == 0.016f);
    gt5p_timing_vblank(); CHECK(gt5p_timing_speed() == 1);
    s_done = true;       CHECK(run(0x301, kOut) && s_page_until != 0);
    wr32(kTr + 0x18, 1);
    gt5p_timing_vblank(); CHECK(gt5p_timing_speed() == 4);
    s_done = false;      run(0x301, kIn);  CHECK(s_seen == 0.032f && s_page_until == 0);
    Sleep(80);           gt5p_timing_vblank(); CHECK(gt5p_timing_speed() == 1);
    CHECK(!run(0x300, kOut2) && s_seen == 0.032f);
    s_done = true;       CHECK(run(0x301, kOut2) && s_page_at == kDraw + 0x1CC && s_page_tr == kTr2);
    s_done = false;      run(0x301, kIn2); CHECK(s_seen == 0.032f && s_page_until == 0);
    wrf(kN + 0x2B0, 0.5f); run(0x300, kOut); CHECK(s_seen == 0.5f);      /* a long gap is left alone */
    wrf(kN + 0x2B0, 0.016f);
    /* the next page without a fade; a race; the context gone with its memory */
    const auto gone = [] { s_change = {}; s_done = true; run(0x300, kOut); s_done = false; return s_page_until != 0; };
    wr32(kTr + 0x18, 1); CHECK(gone()); wr32(kTr + 0x18, 2); gt5p_timing_vblank(); CHECK(s_page_until == 0);
    wr32(kTr + 0x18, 1); CHECK(gone()); s_race = 1; gt5p_timing_vblank(); CHECK(s_page_until == 0); s_race = 0;
    CHECK(gone()); s_page_at = 0x80000000u; gt5p_timing_vblank(); CHECK(s_page_until == 0);
    wr32(kN + 0x1D0, 0x90000000); run(0x300, kOut); CHECK(s_seen == 0.016f);   /* no page change there now */

    puts("-- 60 fps screens");
    s_race = 1;
    CHECK(gt5p_timing_asked() == 0);
    s_set = 2; run(0x201, 0); CHECK(rd32(kApp + 0x1C) == 1 && gt5p_timing_asked() == 2 && s_vblank_saw == 2);
    s_set = 0; run(0x201, 0); CHECK(s_found == 2 && rd32(kApp + 0x1C) == 1 && gt5p_timing_asked() == 2);
    s_set = 1; run(0x201, 0); CHECK(rd32(kApp + 0x1C) == 1 && gt5p_timing_asked() == 1);
    s_set = 0; run(0x201, 0); CHECK(s_found == 1 && gt5p_timing_asked() == 1);
    s_setter = set_two; run(0x200, 0); CHECK(rd32(kApp + 0x1C) == 1);
    run(0x201, 0); CHECK(gt5p_timing_asked() == 2);
    s_setter = set_one; run(0x200, 0); run(0x201, 0); CHECK(gt5p_timing_asked() == 1);
    wr32(kApp + 0x1C, 2); gt5p_timing_vblank(); CHECK(rd32(kApp + 0x1C) == 1);     /* another writer */
    run(0x201, 0); CHECK(gt5p_timing_asked() == 2);
    Sleep(600); CHECK(gt5p_timing_asked() == 0);
    puts(s_bad ? "FAIL" : "PASS");
    return s_bad != 0;
}
