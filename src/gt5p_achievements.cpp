/* RecompLauncher Achievements bridge (SDK format version 1) for GT5.
 *
 * Protocol: one JSON object per line over the RL_SESSION Windows named pipe
 * (see elripalda/RecompAchievements docs/SPEC.md).
 *
 * Environment switches:
 *   RL_SESSION            - set by RecompLauncher (\\.\pipe\RecompLauncher-<id>).
 *                           Unset -> complete no-op.
 *   GT5P_ACHIEVEMENTS=0   - disable the bridge even when RL_SESSION is set.
 *   GT5P_ACH_NATIVE_LIST=0 - skip sending native_list parsed from TROPHY.TRP.
 */
#include "gt5p_achievements.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#ifndef GT5P_ACH_STANDALONE
#include "ppu_context.h"
#endif

#ifndef GT5P_TITLE_ID
#define GT5P_TITLE_ID "BCUS98114"
#endif

#ifndef GT5P_ACH_VERSION
#define GT5P_ACH_VERSION ""
#endif

#ifndef GT5P_ACH_GAME_ID
#define GT5P_ACH_GAME_ID "project-tourline-5"
#endif

#define GT5P_ACH_SDK_VERSION 1
#define GT5P_ACH_MAX_LINE    (256u * 1024u)
#define GT5P_ACH_MAX_CTX     16

/* ---------------------------------------------------------------------------
 * Internal channel state
 * -----------------------------------------------------------------------*/

namespace {

struct TrophyMeta {
    uint32_t    id = 0;
    char        grade = 'B';   /* 'P', 'G', 'S', 'B' */
    std::string name;
    std::string detail;
};

struct TrophyCtxInfo {
    int32_t  ctx_id = 0;
    char     comm_id[16] = {};     /* e.g. "NPWR00651" */
    uint8_t  comm_num = 0;         /* e.g. 0 -> NPWR00651_00 */
    bool     in_use = false;
};

std::mutex               g_lock;
#ifdef _WIN32
HANDLE                   g_pipe = INVALID_HANDLE_VALUE;
#endif
std::atomic<bool>        g_connected{false};
std::atomic<bool>        g_quiet{false};
std::atomic<uint64_t>    g_frame{0};
bool                     g_native_list_sent = false;
std::string              g_inbuf;
std::vector<std::string> g_casual_sent;
TrophyCtxInfo            g_ctxs[GT5P_ACH_MAX_CTX];

static uint32_t read_be32(const uint8_t* p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

static uint64_t read_be64(const uint8_t* p)
{
    return ((uint64_t)read_be32(p) << 32) | (uint64_t)read_be32(p + 4);
}

static void json_append_escaped(std::string& out, const char* s, size_t max_chars = 200)
{
    out.push_back('"');
    if (s) {
        size_t count = 0;
        for (const unsigned char* p = (const unsigned char*)s; *p && count < max_chars; ++p, ++count) {
            unsigned char c = *p;
            switch (c) {
                case '"':  out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\b': out += "\\b";  break;
                case '\f': out += "\\f";  break;
                case '\n': out += "\\n";  break;
                case '\r': out += "\\r";  break;
                case '\t': out += "\\t";  break;
                default:
                    if (c < 0x20) {
                        char esc[8];
                        snprintf(esc, sizeof esc, "\\u%04x", (unsigned)c);
                        out += esc;
                    } else {
                        out.push_back((char)c);
                    }
                    break;
            }
        }
    }
    out.push_back('"');
}

static void close_pipe_locked()
{
#ifdef _WIN32
    if (g_pipe != INVALID_HANDLE_VALUE) {
        CloseHandle(g_pipe);
        g_pipe = INVALID_HANDLE_VALUE;
    }
#endif
    g_connected.store(false, std::memory_order_release);
}

static bool open_pipe_locked(const char* session)
{
#ifdef _WIN32
    char path[320];
    if (strncmp(session, "\\\\.\\pipe\\", 9) == 0)
        snprintf(path, sizeof path, "%s", session);
    else
        snprintf(path, sizeof path, "\\\\.\\pipe\\%s", session);

    HANDLE h = INVALID_HANDLE_VALUE;
    /* RecompLauncher keeps a spare pipe instance ready; while it swaps, the
     * pipe can briefly return ERROR_PIPE_BUSY. Match rl_achievements.c. */
    for (int tries = 0; tries < 4; ++tries) {
        h = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (h != INVALID_HANDLE_VALUE || GetLastError() != ERROR_PIPE_BUSY) break;
        if (!WaitNamedPipeA(path, 1000)) break;
    }
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD mode = PIPE_READMODE_BYTE;
    SetNamedPipeHandleState(h, &mode, NULL, NULL);
    g_pipe = h;
    g_connected.store(true, std::memory_order_release);
    return true;
#else
    (void)session;
    return false;
#endif
}

static void send_line_locked(const std::string& line)
{
#ifdef _WIN32
    if (g_pipe == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    const char nl = '\n';
    if (!WriteFile(g_pipe, line.data(), (DWORD)line.size(), &written, NULL) ||
        written != (DWORD)line.size() ||
        !WriteFile(g_pipe, &nl, 1, &written, NULL) ||
        written != 1) {
        close_pipe_locked();
    }
#else
    (void)line;
#endif
}

static void send_line(const std::string& line)
{
    std::lock_guard<std::mutex> guard(g_lock);
    send_line_locked(line);
}

static void handle_incoming_line(const std::string& line)
{
    /* Only launcher->game messages relevant to PS3 native mode: "quiet". */
    if (line.find("\"t\":\"quiet\"") != std::string::npos ||
        line.find("\"t\": \"quiet\"") != std::string::npos) {
        g_quiet.store(true, std::memory_order_release);
    }
}

static void pump_incoming_locked()
{
#ifdef _WIN32
    if (g_pipe == INVALID_HANDLE_VALUE) return;
    char chunk[4096];
    for (;;) {
        DWORD avail = 0;
        if (!PeekNamedPipe(g_pipe, NULL, 0, NULL, &avail, NULL)) {
            close_pipe_locked();
            return;
        }
        if (avail == 0) return;
        DWORD want = avail < sizeof(chunk) ? avail : (DWORD)sizeof(chunk);
        DWORD got = 0;
        if (!ReadFile(g_pipe, chunk, want, &got, NULL)) {
            close_pipe_locked();
            return;
        }
        if (got == 0) return;
        if (g_inbuf.size() + got > GT5P_ACH_MAX_LINE) {
            g_inbuf.clear();
            continue;
        }
        g_inbuf.append(chunk, got);
        for (;;) {
            size_t nl = g_inbuf.find('\n');
            if (nl == std::string::npos) break;
            std::string line = g_inbuf.substr(0, nl);
            g_inbuf.erase(0, nl + 1);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!line.empty()) handle_incoming_line(line);
        }
    }
#endif
}

/* ---------------------------------------------------------------------------
 * TROPHY.TRP + TROP.SFM parser (reads metadata from the player's own disc)
 * -----------------------------------------------------------------------*/

static std::string xml_unescape(const std::string& in)
{
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '&') {
            size_t semi = in.find(';', i + 1);
            if (semi != std::string::npos && semi - i <= 10) {
                std::string ent = in.substr(i + 1, semi - i - 1);
                if (ent == "amp") { out.push_back('&'); i = semi; continue; }
                if (ent == "lt")  { out.push_back('<'); i = semi; continue; }
                if (ent == "gt")  { out.push_back('>'); i = semi; continue; }
                if (ent == "quot") { out.push_back('"'); i = semi; continue; }
                if (ent == "apos") { out.push_back('\''); i = semi; continue; }
                if (ent.size() >= 2 && ent[0] == '#') {
                    unsigned long cp = (ent[1] == 'x' || ent[1] == 'X')
                        ? strtoul(ent.c_str() + 2, nullptr, 16)
                        : strtoul(ent.c_str() + 1, nullptr, 10);
                    if (cp > 0 && cp < 0x80) {
                        out.push_back((char)cp);
                        i = semi;
                        continue;
                    }
                }
            }
        }
        out.push_back(in[i]);
    }
    return out;
}

static bool extract_attr(const std::string& tag, const char* attr, std::string& out)
{
    std::string key = std::string(attr) + "=\"";
    size_t pos = tag.find(key);
    if (pos == std::string::npos) return false;
    pos += key.size();
    size_t end = tag.find('"', pos);
    if (end == std::string::npos) return false;
    out = tag.substr(pos, end - pos);
    return true;
}

static std::string extract_elem(const std::string& body, const char* tag)
{
    std::string open = std::string("<") + tag + ">";
    std::string close = std::string("</") + tag + ">";
    size_t a = body.find(open);
    if (a == std::string::npos) return {};
    a += open.size();
    size_t b = body.find(close, a);
    if (b == std::string::npos) return {};
    return xml_unescape(body.substr(a, b - a));
}

static bool parse_trop_sfm(const std::string& xml, std::vector<TrophyMeta>& out)
{
    out.clear();
    size_t pos = 0;
    while ((pos = xml.find("<trophy ", pos)) != std::string::npos) {
        size_t tag_end = xml.find('>', pos);
        if (tag_end == std::string::npos) break;
        bool self_close = (tag_end > pos && xml[tag_end - 1] == '/');
        std::string header = xml.substr(pos, tag_end - pos + 1);
        size_t next_pos = tag_end + 1;
        std::string inner;
        if (!self_close) {
            size_t close = xml.find("</trophy>", next_pos);
            if (close == std::string::npos) break;
            inner = xml.substr(next_pos, close - next_pos);
            next_pos = close + 9;
        }
        pos = next_pos;

        std::string id_s, type_s;
        if (!extract_attr(header, "id", id_s)) continue;
        extract_attr(header, "ttype", type_s);

        TrophyMeta m;
        m.id = (uint32_t)strtoul(id_s.c_str(), nullptr, 10);
        m.grade = type_s.empty() ? 'B' : type_s[0];
        m.name = extract_elem(inner, "name");
        m.detail = extract_elem(inner, "detail");
        out.push_back(std::move(m));
    }
    return !out.empty();
}

static bool load_trophy_trp(const std::string& path, std::vector<TrophyMeta>& out)
{
    FILE* fp = fopen(path.c_str(), "rb");
    if (!fp) return false;

    uint8_t hdr[64];
    if (fread(hdr, 1, sizeof hdr, fp) != sizeof hdr) { fclose(fp); return false; }
    if (read_be32(hdr) != 0xDCA24D00u) { fclose(fp); return false; }

    const uint64_t fsize  = read_be64(hdr + 8);
    const uint32_t nfiles = read_be32(hdr + 16);
    const uint32_t esize  = read_be32(hdr + 20);
    if (nfiles == 0 || nfiles > 1024 || esize < 48 || esize > 256) {
        fclose(fp);
        return false;
    }

    uint64_t sfm_off = 0, sfm_sz = 0;
    std::vector<uint8_t> entry(esize);
    for (uint32_t i = 0; i < nfiles; ++i) {
        if (fread(entry.data(), 1, esize, fp) != esize) { fclose(fp); return false; }
        char name[33];
        memcpy(name, entry.data(), 32);
        name[32] = '\0';
        if (strcmp(name, "TROP.SFM") == 0) {
            sfm_off = read_be64(entry.data() + 32);
            sfm_sz  = read_be64(entry.data() + 40);
            break;
        }
    }
    if (sfm_sz == 0 || sfm_sz > (2u << 20) || sfm_off + sfm_sz > fsize) {
        fclose(fp);
        return false;
    }

    std::string xml((size_t)sfm_sz, '\0');
    if (fseek(fp, (long)sfm_off, SEEK_SET) != 0 ||
        fread(&xml[0], 1, (size_t)sfm_sz, fp) != (size_t)sfm_sz) {
        fclose(fp);
        return false;
    }
    fclose(fp);
    return parse_trop_sfm(xml, out);
}

static bool is_absolute_path(const char* p)
{
    if (!p || !*p) return false;
    if (p[0] == '/' || p[0] == '\\') return true;
    return p[1] == ':' && (p[2] == '/' || p[2] == '\\');
}

static std::string join_path(const std::string& a, const std::string& b)
{
    if (a.empty()) return b;
    char last = a.back();
    if (last == '/' || last == '\\') return a + b;
    return a + "/" + b;
}

static bool find_and_load_trp(const char* comm_id, uint8_t comm_num, std::vector<TrophyMeta>& out)
{
    char subdir[32];
    if (strchr(comm_id, '_'))
        snprintf(subdir, sizeof subdir, "%s", comm_id);
    else
        snprintf(subdir, sizeof subdir, "%.9s_%02u", comm_id, (unsigned)comm_num);

    const char* vfs = getenv("PS3_VFS_ROOT");
    const std::string root = (vfs && *vfs) ? vfs : ".";
    const char* gd = getenv("GT5P_GAME_DIR");
    const std::string game_dir = (gd && *gd) ? gd : "input/pkg/";
    const std::string rel_trp = std::string("TROPDIR/") + subdir + "/TROPHY.TRP";

    std::vector<std::string> candidates;
    if (is_absolute_path(game_dir.c_str()))
        candidates.push_back(join_path(game_dir, rel_trp));
    else
        candidates.push_back(join_path(join_path(root, game_dir), rel_trp));

    /* Update install or fallback locations. */
    candidates.push_back(join_path(root, std::string("gamedata/dev_hdd0/game/") + GT5P_TITLE_ID + "/" + rel_trp));
    candidates.push_back(join_path(game_dir, rel_trp));

    for (const auto& p : candidates) {
        if (load_trophy_trp(p, out)) {
            printf("[achievements] loaded %zu trophies from %s\n", out.size(), p.c_str());
            return true;
        }
    }
    return false;
}

/* Map PS3 trophy grade to gamerscore for RecompLauncher's points_of():
 *   1..=10 -> 5 pts (Bronze), 11..=25 -> 10 pts (Silver), >50 -> 50 pts (Gold).
 * Platinum (id 0) is omitted per SPEC.md: finishing the list earns Mastered. */
static uint32_t trophy_grade_gamerscore(char grade)
{
    switch (grade) {
        case 'G': case 'g': return 90;  /* -> 50 pts */
        case 'S': case 's': return 25;  /* -> 10 pts */
        default:            return 10;  /* -> 5 pts (Bronze) */
    }
}

static void send_native_list_once(const char* comm_id, uint8_t comm_num)
{
    const char* opt = getenv("GT5P_ACH_NATIVE_LIST");
    if (opt && opt[0] == '0') return;
    {
        std::lock_guard<std::mutex> guard(g_lock);
        if (g_native_list_sent || !g_connected.load(std::memory_order_relaxed)) return;
    }

    std::vector<TrophyMeta> trophies;
    if (!find_and_load_trp(comm_id, comm_num, trophies)) return;

    std::string msg = "{\"t\":\"native_list\",\"achievements\":[";
    bool first = true;
    for (const auto& t : trophies) {
        if (t.id == 0 || t.grade == 'P' || t.grade == 'p') continue;
        if (!first) msg.push_back(',');
        first = false;
        char head[32];
        snprintf(head, sizeof head, "{\"id\":%u,\"title\":", t.id);
        msg += head;
        json_append_escaped(msg, t.name.c_str(), 200);
        msg += ",\"description\":";
        json_append_escaped(msg, t.detail.c_str(), 200);
        char tail[32];
        snprintf(tail, sizeof tail, ",\"gamerscore\":%u}", trophy_grade_gamerscore(t.grade));
        msg += tail;
    }
    msg += "]}";

    if (first) return; /* no non-platinum trophies */
    std::lock_guard<std::mutex> guard(g_lock);
    if (g_native_list_sent) return;
    g_native_list_sent = true;
    send_line_locked(msg);
}

/* Reads gamedata/trophies/<commId>.json (written by ps3recomp's sceNpTrophy.c)
 * and reports each already-unlocked non-platinum trophy with earlier=true. */
static void report_earlier_unlocks(const char* comm_id)
{
    if (!comm_id || !*comm_id) return;
    const char* storage = getenv("GT5P_TROPHY_STORAGE");
    char filepath[512];
    snprintf(filepath, sizeof filepath, "%s/%s.json",
             (storage && *storage) ? storage : "gamedata/trophies", comm_id);

    FILE* fp = fopen(filepath, "r");
    if (!fp) return;

    char line[256];
    while (fgets(line, sizeof line, fp)) {
        const char* id_pos = strstr(line, "\"id\":");
        if (!id_pos) continue;
        unsigned tid = 0;
        if (sscanf(id_pos, "\"id\": %u", &tid) == 1 && tid > 0 && tid < 128) {
            char msg[96];
            snprintf(msg, sizeof msg, "{\"t\":\"native\",\"id\":%u,\"earlier\":true}", tid);
            send_line(msg);
        }
    }
    fclose(fp);
}

static void report_native_unlock(uint32_t trophy_id)
{
    if (trophy_id == 0) return; /* Platinum: RecompLauncher awards Mastered on completion */
    if (!g_connected.load(std::memory_order_acquire)) return;
    char msg[96];
    snprintf(msg, sizeof msg, "{\"t\":\"native\",\"id\":%u,\"frame\":%llu}",
             trophy_id, (unsigned long long)g_frame.load(std::memory_order_relaxed));
    send_line(msg);
}

static void report_save_loaded()
{
    if (!g_connected.load(std::memory_order_acquire)) return;
    char msg[64];
    snprintf(msg, sizeof msg, "{\"t\":\"save_loaded\",\"frame\":%llu}",
             (unsigned long long)g_frame.load(std::memory_order_relaxed));
    send_line(msg);
}

static void remember_ctx(int32_t ctx_id, const char* comm_id, uint8_t comm_num)
{
    std::lock_guard<std::mutex> guard(g_lock);
    for (auto& c : g_ctxs) {
        if (!c.in_use || c.ctx_id == ctx_id) {
            c.in_use = true;
            c.ctx_id = ctx_id;
            snprintf(c.comm_id, sizeof c.comm_id, "%.9s", comm_id ? comm_id : "");
            c.comm_num = comm_num;
            return;
        }
    }
}

static bool lookup_ctx(int32_t ctx_id, char* comm_id_out, size_t cap, uint8_t* comm_num_out)
{
    std::lock_guard<std::mutex> guard(g_lock);
    for (const auto& c : g_ctxs) {
        if (c.in_use && c.ctx_id == ctx_id) {
            snprintf(comm_id_out, cap, "%s", c.comm_id);
            if (comm_num_out) *comm_num_out = c.comm_num;
            return true;
        }
    }
    return false;
}

static void forget_ctx(int32_t ctx_id)
{
    std::lock_guard<std::mutex> guard(g_lock);
    for (auto& c : g_ctxs) {
        if (c.in_use && c.ctx_id == ctx_id) {
            c.in_use = false;
            return;
        }
    }
}

/* ---------------------------------------------------------------------------
 * HLE wrappers (registered via ps3_hle_register_ctx only when connected)
 * -----------------------------------------------------------------------*/

#ifndef GT5P_ACH_STANDALONE

extern "C" {
extern uint8_t* vm_base;
uint32_t vm_read32(uint64_t a);
void ps3_hle_register_ctx(uint32_t nid, const char* name, void (*fn)(ppu_context*));

/* Real runtime HLE implementations */
int32_t sceNpTrophyCreateContext(void* context, const void* commId, const void* commSign, uint64_t options);
int32_t sceNpTrophyDestroyContext(int32_t context);
int32_t sceNpTrophyRegisterContext(int32_t context, int32_t handle, uint32_t statusCb, uint32_t arg, uint64_t options);
int32_t sceNpTrophyUnlockTrophy(int32_t context, int32_t handle, int32_t trophyId, void* platinumId);

void    ps3_savedata_list_auto_load(ppu_context* ctx);
void    ps3_savedata_user_auto_load(ppu_context* ctx);
int32_t cellSaveDataAutoLoad2(uint32_t, const char*, uint32_t, void*, void*, void*, uint32_t, void*);
int32_t cellSaveDataAutoLoad(uint32_t, const char*, uint32_t, void*, void*, void*, uint32_t, void*);
int32_t cellSaveDataFixedLoad2(uint32_t, void*, void*, void*, void*, void*, uint32_t, void*);
int32_t cellSaveDataFixedLoad(uint32_t, void*, void*, void*, void*, void*, uint32_t);
int32_t cellSaveDataListLoad2(uint32_t, void*, void*, void*, void*, void*, uint32_t, void*);
int32_t cellSaveDataListLoad(uint32_t, void*, void*, void*, void*, void*, uint32_t);
int32_t cellSaveDataUserAutoLoad(uint32_t, uint32_t, const char*, uint32_t, void*, void*, void*, uint32_t);
}

static void hle_trophy_create_context(ppu_context* ctx)
{
    uint32_t ctx_ea  = (uint32_t)ctx->gpr[3];
    uint32_t comm_ea = (uint32_t)ctx->gpr[4];
    int32_t r = sceNpTrophyCreateContext(
        (void*)(uintptr_t)ctx_ea,
        (const void*)(uintptr_t)comm_ea,
        (const void*)(uintptr_t)(uint32_t)ctx->gpr[5],
        ctx->gpr[6]);
    ctx->gpr[3] = (uint64_t)(int64_t)r;
    if (r == 0 && ctx_ea && comm_ea && vm_base) {
        int32_t ctx_id = (int32_t)vm_read32(ctx_ea);
        const char* comm_data = (const char*)(vm_base + comm_ea);
        uint8_t comm_num = vm_base[comm_ea + 10]; /* SceNpCommunicationId: data[9], term, num */
        remember_ctx(ctx_id, comm_data, comm_num);
    }
}

static void hle_trophy_destroy_context(ppu_context* ctx)
{
    int32_t ctx_id = (int32_t)ctx->gpr[3];
    int32_t r = sceNpTrophyDestroyContext(ctx_id);
    ctx->gpr[3] = (uint64_t)(int64_t)r;
    if (r == 0) forget_ctx(ctx_id);
}

static void hle_trophy_register_context(ppu_context* ctx)
{
    int32_t ctx_id = (int32_t)ctx->gpr[3];
    int32_t r = sceNpTrophyRegisterContext(
        ctx_id, (int32_t)ctx->gpr[4], (uint32_t)ctx->gpr[5],
        (uint32_t)ctx->gpr[6], ctx->gpr[7]);
    ctx->gpr[3] = (uint64_t)(int64_t)r;
    if (r == 0) {
        char comm_id[16] = {};
        uint8_t comm_num = 0;
        if (lookup_ctx(ctx_id, comm_id, sizeof comm_id, &comm_num) && comm_id[0]) {
            send_native_list_once(comm_id, comm_num);
            report_earlier_unlocks(comm_id);
        }
    }
}

static void hle_trophy_unlock(ppu_context* ctx)
{
    int32_t trophy_id = (int32_t)ctx->gpr[5];
    int32_t r = sceNpTrophyUnlockTrophy(
        (int32_t)ctx->gpr[3], (int32_t)ctx->gpr[4],
        trophy_id, (void*)(uintptr_t)(uint32_t)ctx->gpr[6]);
    ctx->gpr[3] = (uint64_t)(int64_t)r;
    if (r == 0 && trophy_id > 0) {
        report_native_unlock((uint32_t)trophy_id);
    }
}

static void hle_savedata_list_auto_load(ppu_context* ctx)
{
    ps3_savedata_list_auto_load(ctx);
    if ((int32_t)ctx->gpr[3] == 0) report_save_loaded();
}

static void hle_savedata_auto_load2(ppu_context* ctx)
{
    int32_t r = cellSaveDataAutoLoad2(
        (uint32_t)ctx->gpr[3], (const char*)(uintptr_t)(uint32_t)ctx->gpr[4],
        (uint32_t)ctx->gpr[5], (void*)(uintptr_t)(uint32_t)ctx->gpr[6],
        (void*)(uintptr_t)(uint32_t)ctx->gpr[7], (void*)(uintptr_t)(uint32_t)ctx->gpr[8],
        (uint32_t)ctx->gpr[9], (void*)(uintptr_t)(uint32_t)ctx->gpr[10]);
    ctx->gpr[3] = (uint64_t)(int64_t)r;
    if (r == 0) report_save_loaded();
}

static void hle_savedata_auto_load(ppu_context* ctx)
{
    int32_t r = cellSaveDataAutoLoad(
        (uint32_t)ctx->gpr[3], (const char*)(uintptr_t)(uint32_t)ctx->gpr[4],
        (uint32_t)ctx->gpr[5], (void*)(uintptr_t)(uint32_t)ctx->gpr[6],
        (void*)(uintptr_t)(uint32_t)ctx->gpr[7], (void*)(uintptr_t)(uint32_t)ctx->gpr[8],
        (uint32_t)ctx->gpr[9], (void*)(uintptr_t)(uint32_t)ctx->gpr[10]);
    ctx->gpr[3] = (uint64_t)(int64_t)r;
    if (r == 0) report_save_loaded();
}

static void hle_savedata_fixed_load2(ppu_context* ctx)
{
    int32_t r = cellSaveDataFixedLoad2(
        (uint32_t)ctx->gpr[3], (void*)(uintptr_t)(uint32_t)ctx->gpr[4],
        (void*)(uintptr_t)(uint32_t)ctx->gpr[5], (void*)(uintptr_t)(uint32_t)ctx->gpr[6],
        (void*)(uintptr_t)(uint32_t)ctx->gpr[7], (void*)(uintptr_t)(uint32_t)ctx->gpr[8],
        (uint32_t)ctx->gpr[9], (void*)(uintptr_t)(uint32_t)ctx->gpr[10]);
    ctx->gpr[3] = (uint64_t)(int64_t)r;
    if (r == 0) report_save_loaded();
}

static void hle_savedata_fixed_load(ppu_context* ctx)
{
    int32_t r = cellSaveDataFixedLoad(
        (uint32_t)ctx->gpr[3], (void*)(uintptr_t)(uint32_t)ctx->gpr[4],
        (void*)(uintptr_t)(uint32_t)ctx->gpr[5], (void*)(uintptr_t)(uint32_t)ctx->gpr[6],
        (void*)(uintptr_t)(uint32_t)ctx->gpr[7], (void*)(uintptr_t)(uint32_t)ctx->gpr[8],
        (uint32_t)ctx->gpr[9]);
    ctx->gpr[3] = (uint64_t)(int64_t)r;
    if (r == 0) report_save_loaded();
}

static void hle_savedata_list_load2(ppu_context* ctx)
{
    int32_t r = cellSaveDataListLoad2(
        (uint32_t)ctx->gpr[3], (void*)(uintptr_t)(uint32_t)ctx->gpr[4],
        (void*)(uintptr_t)(uint32_t)ctx->gpr[5], (void*)(uintptr_t)(uint32_t)ctx->gpr[6],
        (void*)(uintptr_t)(uint32_t)ctx->gpr[7], (void*)(uintptr_t)(uint32_t)ctx->gpr[8],
        (uint32_t)ctx->gpr[9], (void*)(uintptr_t)(uint32_t)ctx->gpr[10]);
    ctx->gpr[3] = (uint64_t)(int64_t)r;
    if (r == 0) report_save_loaded();
}

static void hle_savedata_list_load(ppu_context* ctx)
{
    int32_t r = cellSaveDataListLoad(
        (uint32_t)ctx->gpr[3], (void*)(uintptr_t)(uint32_t)ctx->gpr[4],
        (void*)(uintptr_t)(uint32_t)ctx->gpr[5], (void*)(uintptr_t)(uint32_t)ctx->gpr[6],
        (void*)(uintptr_t)(uint32_t)ctx->gpr[7], (void*)(uintptr_t)(uint32_t)ctx->gpr[8],
        (uint32_t)ctx->gpr[9]);
    ctx->gpr[3] = (uint64_t)(int64_t)r;
    if (r == 0) report_save_loaded();
}

static void hle_savedata_user_auto_load(ppu_context* ctx)
{
    /* cellSaveDataUserAutoLoad takes 9 arguments (userdata on guest stack at
     * SP+112); forward to the runtime's 9-arg ctx handler instead of the 8-arg
     * plain-C stub so userdata is preserved. GT5P_ACH_USERAUTOLOAD_9ARG=0: old. */
    static int use_9arg = -1;
    if (use_9arg < 0) {
        const char* e = getenv("GT5P_ACH_USERAUTOLOAD_9ARG");
        use_9arg = !(e && e[0] == '0');
    }
    if (use_9arg) {
        ps3_savedata_user_auto_load(ctx);
        if ((int32_t)ctx->gpr[3] == 0) report_save_loaded();
        return;
    }
    int32_t r = cellSaveDataUserAutoLoad(
        (uint32_t)ctx->gpr[3], (uint32_t)ctx->gpr[4],
        (const char*)(uintptr_t)(uint32_t)ctx->gpr[5], (uint32_t)ctx->gpr[6],
        (void*)(uintptr_t)(uint32_t)ctx->gpr[7], (void*)(uintptr_t)(uint32_t)ctx->gpr[8],
        (void*)(uintptr_t)(uint32_t)ctx->gpr[9], (uint32_t)ctx->gpr[10]);
    ctx->gpr[3] = (uint64_t)(int64_t)r;
    if (r == 0) report_save_loaded();
}

static void register_hle_wrappers()
{
    ps3_hle_register_ctx(0xE3BF9A28u, "sceNpTrophyCreateContext",   hle_trophy_create_context);
    ps3_hle_register_ctx(0x3741ECC7u, "sceNpTrophyDestroyContext",  hle_trophy_destroy_context);
    ps3_hle_register_ctx(0x1197B52Cu, "sceNpTrophyRegisterContext", hle_trophy_register_context);
    ps3_hle_register_ctx(0x8CEEDD21u, "sceNpTrophyUnlockTrophy",    hle_trophy_unlock);

    ps3_hle_register_ctx(0x21425307u, "cellSaveDataListAutoLoad",   hle_savedata_list_auto_load);
    ps3_hle_register_ctx(0xFBD5C856u, "cellSaveDataAutoLoad2",      hle_savedata_auto_load2);
    ps3_hle_register_ctx(0xC22C79B5u, "cellSaveDataAutoLoad",       hle_savedata_auto_load);
    ps3_hle_register_ctx(0x2A8EADA2u, "cellSaveDataFixedLoad2",     hle_savedata_fixed_load2);
    ps3_hle_register_ctx(0x50183B44u, "cellSaveDataFixedLoad",      hle_savedata_fixed_load);
    ps3_hle_register_ctx(0x1DFBFDD6u, "cellSaveDataListLoad2",      hle_savedata_list_load2);
    ps3_hle_register_ctx(0xEF5A353Du, "cellSaveDataListLoad",       hle_savedata_list_load);
    ps3_hle_register_ctx(0xCDC6AEFDu, "cellSaveDataUserAutoLoad",   hle_savedata_user_auto_load);
}

#endif /* !GT5P_ACH_STANDALONE */

} /* namespace */

/* ---------------------------------------------------------------------------
 * Public API
 * -----------------------------------------------------------------------*/

extern "C" void gt5p_achievements_install(void)
{
    const char* en = getenv("GT5P_ACHIEVEMENTS");
    if (en && en[0] == '0') return;
    const char* session = getenv("RL_SESSION");
    if (!session || !*session) return;

    {
        std::lock_guard<std::mutex> guard(g_lock);
        if (g_connected.load(std::memory_order_relaxed)) return;
        if (!open_pipe_locked(session)) {
            fprintf(stderr, "[achievements] could not connect to RL_SESSION (%s)\n", session);
            return;
        }
        std::string hello = "{\"t\":\"hello\",\"sdk\":";
        hello += std::to_string(GT5P_ACH_SDK_VERSION);
        hello += ",\"console\":\"ps3\",\"memory\":false,\"game\":";
        json_append_escaped(hello, GT5P_ACH_GAME_ID, 96);
        if (GT5P_ACH_VERSION[0]) {
            hello += ",\"version\":";
            json_append_escaped(hello, GT5P_ACH_VERSION, 48);
        }
        hello.push_back('}');
        send_line_locked(hello);
    }

    atexit(gt5p_achievements_shutdown);
#ifndef GT5P_ACH_STANDALONE
    register_hle_wrappers();
#endif
    printf("[achievements] connected to RecompLauncher (%s)\n", session);
}

extern "C" void gt5p_achievements_frame(void)
{
    if (!g_connected.load(std::memory_order_acquire)) return;
    g_frame.fetch_add(1, std::memory_order_relaxed);
    std::lock_guard<std::mutex> guard(g_lock);
    pump_incoming_locked();
}

extern "C" void gt5p_achievements_casual(const char* reason)
{
    if (!reason || !*reason) return;
    if (!g_connected.load(std::memory_order_acquire)) return;
    std::lock_guard<std::mutex> guard(g_lock);
    for (const auto& prev : g_casual_sent) {
        if (prev == reason) return;
    }
    g_casual_sent.emplace_back(reason);
    std::string msg = "{\"t\":\"casual\",\"reason\":";
    json_append_escaped(msg, reason, 40);
    msg.push_back('}');
    send_line_locked(msg);
}

extern "C" int gt5p_achievements_connected(void)
{
    return g_connected.load(std::memory_order_acquire) ? 1 : 0;
}

extern "C" int gt5p_achievements_quiet_toasts(void)
{
    return g_quiet.load(std::memory_order_acquire) ? 1 : 0;
}

extern "C" void gt5p_achievements_shutdown(void)
{
    std::lock_guard<std::mutex> guard(g_lock);
    close_pipe_locked();
    g_inbuf.clear();
    g_casual_sent.clear();
    g_native_list_sent = false;
    g_quiet.store(false, std::memory_order_release);
}

#ifdef GT5P_ACH_STANDALONE
/* Host test entry points for scripts/test/achievements.py */
extern "C" void gt5p_achievements_test_register(const char* comm_id, uint8_t comm_num)
{
    send_native_list_once(comm_id, comm_num);
    report_earlier_unlocks(comm_id);
}
extern "C" void gt5p_achievements_test_unlock(uint32_t trophy_id)
{
    report_native_unlock(trophy_id);
}
extern "C" void gt5p_achievements_test_save_loaded(void)
{
    report_save_loaded();
}
#endif
