/* Where finished car parts lie (part of gt5p_native_carkeep.h). The memory is the runtime's: rsx_kept.h.
 *
 * Pages of 4 KB. A part has pages of its own, a hand goes round, and what no picture used for a while makes room, part by part. The
 * memory grows by 16 MB at a time. The method is gt5-recomp's native_carstore.h (MIT, third_party_notices/gt5-recomp-LICENSE.txt).
 *
 * Who draws a part says so first (cs_use), and the part stays for the next CS_AGE pictures. Using and giving away meet in one word, the
 * picture of the last use: who gives away puts CS_GONE there if the word is still the one it saw. So a part is in use or gone, never both.
 */
#define CS_AGE   8u                          /* pictures. The walker is one or two behind the jobs */
#define CS_GONE  0xFFFFFFFFu
#define CS_STEP  4096u                       /* 16 MB in pages; no part lies across two steps */
#define CS_PAGES (RSX_KEPT_SIZE >> 12)

typedef struct {
    volatile long used, gen;                 /* of a part's first page: picture of the last use; which part it is, 0: none */
    uint32_t len;                            /* pages */
} CsPage;
static CsPage* s_cs;
static uint32_t s_cs_open, s_cs_most, s_cs_hand, s_cs_gen, s_cs_short;      /* all under s_cs_lock; pages */
static volatile long s_cs_lock;
static volatile long long s_cs_given;

static uint32_t cs_mb_left(void)
{
    MEMORYSTATUSEX m; m.dwLength = sizeof m;
    return GlobalMemoryStatusEx(&m) ? (uint32_t)((m.ullAvailPageFile < m.ullAvailPhys ? m.ullAvailPageFile : m.ullAvailPhys) >> 20) : 0u;
}
static int cs_much_memory(void)
{
    MEMORYSTATUSEX m; m.dwLength = sizeof m;
    return GlobalMemoryStatusEx(&m) && m.ullTotalPhys > (12ull << 30);
}
static int cs_init(void)
{
    const char* e = getenv("GT5P_CAR_KEEP_MB");
    uint32_t mb = e && *e ? (uint32_t)atoi(e) : cs_much_memory() ? 256u : 96u;
    mb = (mb < 16u ? 16u : mb > RSX_KEPT_SIZE >> 20 ? RSX_KEPT_SIZE >> 20 : mb) & ~15u;
    if (!rsx_kept_open()) return 0;
    s_cs = (CsPage*)calloc(CS_PAGES, sizeof *s_cs);
    s_cs_most = mb << 8;
    return s_cs != NULL;
}

/* 0: it was given away */
static inline int cs_use(uint32_t page, long gen, uint32_t now)
{
    CsPage* p = &s_cs[page];
    long was = p->used;
    while (was != (long)CS_GONE && (int32_t)(now - (uint32_t)was) > 0) {
        const long is = _InterlockedCompareExchange(&p->used, (long)now, was);
        if (is == was) break;
        was = is;
    }
    return was != (long)CS_GONE && _InterlockedOr(&p->gen, 0) == gen;
}

static inline int cs_old(uint32_t p, uint32_t now, uint32_t age)
{
    const long u = s_cs[p].used;
    return u == (long)CS_GONE || (int32_t)(now - (uint32_t)u) >= (int32_t)(s_cs[p].gen ? age : CS_AGE);
}
/* n pages in a row, free or not used for `age` pictures. Looks at `most` parts */
static int cs_take(uint32_t n, uint32_t now, uint32_t age, uint32_t most, uint32_t* at)
{
    uint32_t p = s_cs_hand < s_cs_open ? s_cs_hand : 0u, from = p, seen = 0;
    if (!s_cs_open) return 0;
    for (; most-- && seen <= s_cs_open; ) {
        if (!(p & (CS_STEP - 1u))) from = p;
        const uint32_t next = p + s_cs[p].len;
        seen += s_cs[p].len;
        if (!cs_old(p, now, age)) from = next;
        else if (next - from >= n) {
            uint32_t q = from;
            for (; q < next; q += s_cs[q].len) {
                const long was = s_cs[q].used;
                if (was != (long)CS_GONE && (!cs_old(q, now, age) || _InterlockedCompareExchange(&s_cs[q].used, (long)CS_GONE, was) != was)) break;
                if (_InterlockedExchange(&s_cs[q].gen, 0)) s_cs_given++;
            }
            if (q == next) {
                if (next - from > n) { s_cs[from + n].gen = 0; s_cs[from + n].len = next - from - n; _InterlockedExchange(&s_cs[from + n].used, (long)CS_GONE); }
                s_cs[from].len = n;
                s_cs_hand = from + n;
                *at = from;
                return 1;
            }
            from = next;                     /* one of them has just been drawn */
        }
        p = next;
        if (p >= s_cs_open) p = from = 0;
    }
    return 0;
}
static int cs_grow(uint32_t now)
{
    if (s_cs_open + CS_STEP > s_cs_most || (s_cs_short && (int32_t)(now - s_cs_short) < 0)) return 0;
    if (cs_mb_left() < 1536u || !rsx_kept_commit(s_cs_open << 12, CS_STEP << 12)) { s_cs_short = now + 1800u; if (!s_cs_short) s_cs_short = 1; return 0; }
    s_cs[s_cs_open].len = CS_STEP; s_cs[s_cs_open].gen = 0; s_cs[s_cs_open].used = (long)CS_GONE;
    s_cs_hand = s_cs_open;
    s_cs_open += CS_STEP;
    return 1;
}
/* Room for a part. First what nobody drew for long, as far as a short look finds it, then more memory, then what is younger. A round that found
 * nothing is not made again for a few pictures. */
static int cs_new(uint32_t bytes, uint32_t now, uint32_t* page, long* gen)
{
    static const uint32_t age[3] = { 480u, 90u, CS_AGE };
    static uint32_t none_n[3] = { ~0u, ~0u, ~0u }, none_at[3];
    const uint32_t n = (bytes + 4095u) >> 12;
    uint32_t p = 0;
    if (!n || n > CS_STEP) return 0;
    ck_lock(&s_cs_lock);
    int ok = cs_take(n, now, 2400u, 256u, &p) || (cs_grow(now) && cs_take(n, now, 2400u, 4u, &p));
    for (int i = 0; i < 3 && !ok; i++) {
        if (n >= none_n[i] && now - none_at[i] < 8u) continue;
        ok = cs_take(n, now, age[i], ~0u, &p);
        none_n[i] = ok ? ~0u : n; none_at[i] = now;
    }
    if (ok) {
        if (!++s_cs_gen || s_cs_gen > 0x7FFFFFFFu) s_cs_gen = 1u;
        *page = p; *gen = (long)s_cs_gen;
        _InterlockedExchange(&s_cs[p].used, (long)now);
        _InterlockedExchange(&s_cs[p].gen, (long)s_cs_gen);
    }
    ck_unlock(&s_cs_lock);
    return ok;
}
