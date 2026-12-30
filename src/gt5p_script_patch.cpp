/* Changes to the game's own menu scripts, made in memory while a script is read.
 *
 * GT5's menus and race screens are compiled scripts ("ADCH012"). gt5p_script_load.cpp reads each one whole before
 * the game does, and hands it to gt5p_script_patch, which changes the copy in memory: nothing on the player's disc is touched, and a
 * script this does not recognise (another version, a mod's) stays as it is. A change is found by what the code does, not by
 * an address, so one description serves 01.04 and 02.11. It keeps the file's size: what is replaced is filled up with
 * instructions that do nothing.
 *
 * The file: the magic, a table of strings (numbers in it take one byte up to 127 and more above), then the outermost
 * function. A function has a header, its number of instructions and the instructions; each has a line number (4 bytes,
 * little-endian), a code and what belongs to it; a function defined inside another one lies between its instructions.
 * Jumps name an instruction by its number in the function.
 *
 * What is changed:
 *  - GT5P_PIT_KEEP_TIRES (1; 0: as the game does): the lists of tires in the pit stop and in the pit plan begin with
 *    "Don't Change". The game knows that choice, -1, everywhere: its text is there, the time it takes (none), and the
 *    engine leaves the tires alone. Only the lists did not have it.
 *
 *  - gt5p_script_second_map: the race display gets a second course map. The game makes one for the second player of a
 *    two-player race and can show the whole track in the replay's map; the same calls are added to a race for one, after the
 *    first map has begun. The room for them is taken from a list of places for 4:3 televisions, which nothing here uses.
 *
 * scripts/test/script_patch.py after any change. */
#include "gt5p_script_patch.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <atomic>
#include <string>
#include <vector>

namespace {
enum Op : uint8_t {
    ATTRIBUTE_DEFINE = 2, ATTRIBUTE_PUSH = 3, BINARY_ASSIGN = 4, BINARY = 5, CALL = 6, CLASS_DEFINE = 7, EVAL = 8, FLOAT_CONST = 9, FUNCTION_DEFINE = 10,
    IMPORT = 11, INT_CONST = 12, JUMP = 13, JUMP_IF_TRUE = 14, JUMP_IF_FALSE = 15, LIST_ASSIGN_OLD = 16, LOCAL_DEFINE = 17,
    LOGICAL_AND_OLD = 18, LOGICAL_OR_OLD = 19, METHOD_DEFINE = 20, MODULE_DEFINE = 21, NIL_CONST = 22, NOP = 23, POP_OLD = 24,
    PRINT = 25, REQUIRE = 26, SET_STATE_OLD = 27, STATIC_DEFINE = 28, STRING_CONST = 29, STRING_PUSH = 30, THROW = 31,
    TRY_CATCH = 32, UNARY_ASSIGN = 33, UNARY = 34, UNDEF = 35, VARIABLE_PUSH = 36, ATTRIBUTE_EVAL = 37, VARIABLE_EVAL = 38,
    SOURCE_FILE = 39, FUNCTION_CONST = 40, METHOD_CONST = 41, LONG_CONST = 43, ASSIGN = 44, LIST_ASSIGN = 45, OBJECT_SELECTOR = 47,
    SYMBOL_CONST = 48, LEAVE = 49, ARRAY_CONST = 50, ARRAY_PUSH = 51, MAP_CONST = 52, MAP_INSERT = 53, POP = 54, SET_STATE = 55,
    VOID_CONST = 56, ASSIGN_POP = 57, U_INT_CONST = 58, U_LONG_CONST = 59, DOUBLE_CONST = 60, ELEMENT_PUSH = 61, ELEMENT_EVAL = 62,
    LOGICAL_AND = 63, LOGICAL_OR = 64, BOOL_CONST = 65, MODULE_CONSTRUCTOR = 66, VA_CALL = 67, CODE_EVAL = 68, DELEGATE_DEFINE = 69,
    LOGICAL_OPTIONAL = 70
};

struct Ins { uint32_t at, end; uint8_t op; int32_t arg; std::vector<uint32_t> syms; };   /* arg: the number, or the only name */
struct Fn { uint32_t name, count_at; std::vector<Ins> ins; };

struct Script {
    uint8_t* b;
    size_t n;
    std::vector<uint8_t>* const all;             /* a script that is still coming in: more() adds to it */
    bool (*const more)(void*);
    void* const arg;
    size_t p = 8;
    bool ok = true;
    std::vector<std::string> str;
    std::vector<Fn> fns;

    Script(uint8_t* file, size_t size) : Script(file, size, nullptr, nullptr, nullptr) {}
    Script(uint8_t* file, size_t size, std::vector<uint8_t>* v, bool (*m)(void*), void* a) : b(file), n(size), all(v), more(m), arg(a) {
        const uint32_t count = num();
        if (count > 200000) ok = false;
        for (uint32_t i = 0; ok && i < count; i++) {
            const uint32_t len = num();
            if (!ok || !here(len)) break;
            str.emplace_back((const char*)b + p, len);
            p += len;
        }
        if (ok) function(0xFFFFFFFFu, 0);
    }
    bool here(size_t k) {
        while (p + k > n) {
            if (!ok || !more || !more(arg)) return ok = false;
            b = all->data();
            n = all->size();
        }
        return true;
    }
    uint8_t u8() { return here(1) ? b[p++] : 0; }
    uint32_t u32() { if (!here(4)) return 0; uint32_t v; memcpy(&v, b + p, 4); p += 4; return v; }
    uint32_t num() {
        const uint8_t c = u8();
        if (c < 0x80) return c;
        const int more = c < 0xC0 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        uint32_t v = more == 4 ? 0 : c & (0x7Fu >> more);
        for (int i = 0; i < more; i++) v = v << 8 | u8();
        return v;
    }
    uint32_t sym() { const uint32_t s = num(); if (s >= str.size()) ok = false; return ok ? s : 0; }
    void names(std::vector<uint32_t>& to) { const uint32_t k = u32(); if (k > 64) ok = false; for (uint32_t i = 0; ok && i < k; i++) to.push_back(sym()); }

    void function(uint32_t name, int depth) {
        if (depth > 40) { ok = false; return; }
        const uint8_t debug = u8(), version = u8();
        if (version < 11 || version > 12) { ok = false; return; }
        if (debug) sym();
        if (version >= 12) u8();
        for (int list = 0; list < 2; list++) {              /* arguments, then what it takes from outside */
            const uint32_t k = u32();
            if (k > 4096) { ok = false; return; }
            for (uint32_t i = 0; ok && i < k; i++) { sym(); u32(); }
        }
        for (int i = 0; i < 4; i++) u32();
        const size_t me = fns.size();
        fns.push_back({name, (uint32_t)p, {}});
        const uint32_t count = u32();
        if (count > 1000000) { ok = false; return; }
        for (uint32_t i = 0; ok && i < count; i++) {
            Ins k = {(uint32_t)p, 0, 0, 0, {}};
            u32();
            k.op = u8();
            switch (k.op) {
            case FUNCTION_DEFINE: case METHOD_DEFINE: { const uint32_t s = sym(); if (ok) function(s, depth + 1); break; }
            case FUNCTION_CONST: case METHOD_CONST: case MODULE_CONSTRUCTOR: function(0xFFFFFFFFu, depth + 1); break;
            case CLASS_DEFINE: k.arg = (int32_t)sym(); names(k.syms); break;
            case MODULE_DEFINE: case ATTRIBUTE_PUSH: case ATTRIBUTE_EVAL: case UNDEF: names(k.syms); break;
            case IMPORT: names(k.syms); sym(); sym(); break;
            case VARIABLE_PUSH: case VARIABLE_EVAL: names(k.syms); k.arg = (int32_t)u32(); break;
            case LONG_CONST: case U_LONG_CONST: case DOUBLE_CONST: case LEAVE: u32(); u32(); break;
            case LIST_ASSIGN: k.arg = (int32_t)u32(); u8(); break;
            case SET_STATE: case BOOL_CONST: k.arg = u8(); break;
            case FLOAT_CONST: case INT_CONST: case U_INT_CONST: case CALL: case VA_CALL: case JUMP: case JUMP_IF_TRUE: case JUMP_IF_FALSE:
            case LOGICAL_AND: case LOGICAL_OR: case LOGICAL_AND_OLD: case LOGICAL_OR_OLD: case STRING_PUSH: case ARRAY_CONST:
            case LIST_ASSIGN_OLD: case TRY_CATCH: case LOGICAL_OPTIONAL: k.arg = (int32_t)u32(); break;
            case BINARY: case BINARY_ASSIGN: case UNARY: case UNARY_ASSIGN: case STATIC_DEFINE: case STRING_CONST: case SYMBOL_CONST:
            case SOURCE_FILE: case LOCAL_DEFINE: case ATTRIBUTE_DEFINE: case DELEGATE_DEFINE: k.arg = (int32_t)sym(); break;
            case EVAL: case NIL_CONST: case NOP: case POP: case VOID_CONST: case ASSIGN: case ASSIGN_POP: case ELEMENT_PUSH: case ELEMENT_EVAL:
            case ARRAY_PUSH: case MAP_CONST: case MAP_INSERT: case THROW: case PRINT: case REQUIRE: case OBJECT_SELECTOR: case CODE_EVAL: case POP_OLD: break;
            default: ok = false;
            }
            k.end = (uint32_t)p;
            if (ok) fns[me].ins.push_back(std::move(k));
        }
    }
    bool is(uint32_t s, const char* name) const { return s < str.size() && str[s] == name; }
};

/* New instructions for a stretch of old ones, on the old ones' line. */
struct Code {
    std::vector<uint8_t> out;
    uint32_t line;
    int count = 0;
    void put(const void* p, size_t k) { out.insert(out.end(), (const uint8_t*)p, (const uint8_t*)p + k); }
    void op(uint8_t o) { put(&line, 4); out.push_back(o); count++; }
    void op(uint8_t o, int32_t v) { op(o); put(&v, 4); }
    void flag(uint8_t o, uint8_t v) { op(o); out.push_back(v); }
};

/* Bytes that do nothing: a value made and dropped (nil takes 10, a name 10 and the length of its number, a flag 11, a number 14)
 * and jumps to the next instruction (9). `first` is the number of the first of them, `text` any name of the table as it is
 * written. False when `room` cannot be made up of these. */
bool fill(Code& c, size_t room, int first, const std::vector<uint8_t>& text) {
    const size_t named = 10 + text.size();
    for (size_t j = 0; j * 9 <= room; j++)
        for (size_t s = 0; j * 9 + s * named <= room; s++)
            for (size_t f = 0; j * 9 + s * named + f * 11 <= room; f++) {
                size_t rest = room - j * 9 - s * named - f * 11, nil = 0;
                while (rest % 14 && rest >= 10) { rest -= 10; nil++; }
                if (rest % 14) continue;
                const int from = c.count;
                for (size_t i = 0; i < nil; i++) { c.op(NIL_CONST); c.op(POP); }
                for (size_t i = 0; i < rest / 14; i++) { c.op(INT_CONST, 0); c.op(POP); }
                for (size_t i = 0; i < f; i++) { c.flag(BOOL_CONST, 0); c.op(POP); }
                for (size_t i = 0; i < s; i++) { c.op(STRING_CONST); c.put(text.data(), text.size()); c.op(POP); }
                for (size_t i = 0; i < j; i++) c.op(JUMP, first + (c.count - from) + 1);
                return true;
            }
    return false;
}

/* A list that is made empty, given a name and read again at once, before what the car's owner has is added to it:
 *     tlist = [];  return tlist + data.cp.getHavingTireList(cond, need, limit);
 * becomes [-1] + ... The four instructions make room for three and the filling. */
int keep_tires(Script& s) {
    int done = 0;
    for (Fn& f : s.fns) {
        if (!s.is(f.name, "get_tire_list")) continue;
        for (size_t i = 0; i + 8 < f.ins.size(); i++) {
            const Ins* k = &f.ins[i];
            if (k[0].op != ARRAY_CONST || k[0].arg != 0 || k[1].op != VARIABLE_PUSH || k[2].op != ASSIGN_POP || k[3].op != VARIABLE_EVAL ||
                k[1].syms != k[3].syms || k[1].arg != k[3].arg) continue;
            size_t j = i + 4;
            while (j < f.ins.size() && j < i + 8 && !(f.ins[j].op == ATTRIBUTE_EVAL && f.ins[j].syms.size() == 1 && s.is(f.ins[j].syms[0], "getHavingTireList"))) j++;
            if (j >= f.ins.size() || j >= i + 8) continue;
            bool jumps = false;                              /* the numbers of what follows change */
            for (const Ins& o : f.ins)
                if ((o.op == JUMP || o.op == JUMP_IF_TRUE || o.op == JUMP_IF_FALSE || o.op == LOGICAL_AND || o.op == LOGICAL_OR ||
                     o.op == LOGICAL_AND_OLD || o.op == LOGICAL_OR_OLD || o.op == LOGICAL_OPTIONAL || o.op == TRY_CATCH) && (uint32_t)o.arg > i) jumps = true;
            if (jumps) continue;
            Code c;
            memcpy(&c.line, s.b + k[0].at, 4);
            /* The name's number as the file writes it: the attribute instruction is line, code, how many (4), the number. */
            const std::vector<uint8_t> text(s.b + f.ins[j].at + 9, s.b + f.ins[j].end);
            const size_t room = k[3].end - k[0].at;
            c.op(ARRAY_CONST, 1);
            c.op(INT_CONST, -1);
            c.op(ARRAY_PUSH);
            /* Filled up before the list is made, so the filling's values never lie on top of it. */
            Code pad;
            pad.line = c.line;
            if (c.out.size() > room || !fill(pad, room - c.out.size(), (int)i, text)) continue;
            memcpy(s.b + k[0].at, pad.out.data(), pad.out.size());
            memcpy(s.b + k[0].at + pad.out.size(), c.out.data(), c.out.size());
            uint32_t count;
            memcpy(&count, s.b + f.count_at, 4);
            count += (uint32_t)(pad.count + c.count - 4);
            memcpy(s.b + f.count_at, &count, 4);
            done++;
            break;
        }
    }
    return done;
}

/* Instructions taken out of a function and others put in their place. */
struct Edit { size_t fn, first, cut; const Code* code; };

bool is_jump(uint8_t o) {
    return o == JUMP || o == JUMP_IF_TRUE || o == JUMP_IF_FALSE || o == LOGICAL_AND || o == LOGICAL_OR || o == LOGICAL_AND_OLD ||
           o == LOGICAL_OR_OLD || o == LOGICAL_OPTIONAL || o == TRY_CATCH;
}

/* Two changes at once in different functions. The file must come out as large as it was; otherwise nothing is written. */
bool apply(Script& s, const Edit (&edits)[2]) {
    std::vector<uint8_t> b(s.b, s.b + s.n);
    size_t from[2], to[2];
    for (int e = 0; e < 2; e++) {
        const Fn& f = s.fns[edits[e].fn];
        const size_t first = edits[e].first, end = first + edits[e].cut;
        if (end >= f.ins.size()) return false;
        from[e] = f.ins[first].at;
        to[e] = f.ins[end].at;
        const int more = edits[e].code->count - (int)edits[e].cut;
        for (const Ins& k : f.ins) {
            if (!is_jump(k.op) || (uint32_t)k.arg <= first) continue;
            if ((uint32_t)k.arg < end) return false;             /* into what goes */
            const int32_t arg = k.arg + more;
            memcpy(&b[k.at + 5], &arg, 4);
        }
        uint32_t count;
        memcpy(&count, &b[f.count_at], 4);
        count += (uint32_t)more;
        memcpy(&b[f.count_at], &count, 4);
    }
    const int a = from[0] < from[1] ? 0 : 1, z = 1 - a;
    if (to[a] > from[z]) return false;
    std::vector<uint8_t> out(b.begin(), b.begin() + from[a]);
    out.insert(out.end(), edits[a].code->out.begin(), edits[a].code->out.end());
    out.insert(out.end(), b.begin() + to[a], b.begin() + from[z]);
    out.insert(out.end(), edits[z].code->out.begin(), edits[z].code->out.end());
    out.insert(out.end(), b.begin() + to[z], b.end());
    if (out.size() != s.n) return false;
    memcpy(s.b, out.data(), s.n);
    return true;
}

std::atomic<bool> s_two{false}, s_has_two{false};

/* After the first map has begun in a race for one player:
 *     DivWork.appendChild(context, MapClip.doCopy());
 *     DivWork.visible = true;
 *     DivWork.MapClip::CourseMapFace.begin(ORG, DivWork.MapClip, DivWork.MapClip::ComCar, 3, map_scale, 0);
 * 3 is the map that shows the whole track. The instructions are those of the two-player race in the same function. */
int second_map(Script& s) {
    for (size_t fi = 0; fi < s.fns.size(); fi++) {
        const Fn& f = s.fns[fi];
        if (!s.is(f.name, "onInitialize")) continue;
        const auto& k = f.ins;
        const auto name = [&](size_t i, uint8_t op, const char* n, size_t at = 0) { return i < k.size() && k[i].op == op && at < k[i].syms.size() && s.is(k[i].syms[at], n); };
        size_t append = 0, copy = 0, show = 0, begin = 0, begin_end = 0, mode = 0, map = 0, last = 0;
        for (size_t i = 1; i + 8 < k.size(); i++) {
            if (!append && name(i, VARIABLE_EVAL, "DivWork") && name(i + 1, ATTRIBUTE_EVAL, "appendChild") && name(i + 2, VARIABLE_EVAL, "context")) append = i;
            if (!copy && name(i, ATTRIBUTE_EVAL, "doCopy") && k[i + 1].op == CALL && k[i + 1].arg == 0) copy = i;
            if (!show && k[i].op == BOOL_CONST && k[i].arg == 1 && name(i + 1, VARIABLE_EVAL, "DivWork") && name(i + 2, ATTRIBUTE_PUSH, "visible") && k[i + 3].op == ASSIGN_POP) show = i;
            const bool other = name(i, VARIABLE_EVAL, "DivWork") && name(i + 1, ATTRIBUTE_EVAL, "CourseMapFace", 1) && name(i + 2, ATTRIBUTE_EVAL, "begin");
            const bool own = name(i, VARIABLE_EVAL, "CourseMapFace", 1) && name(i, VARIABLE_EVAL, "MapClip") && name(i + 1, ATTRIBUTE_EVAL, "begin");
            if (!other && !own) continue;
            size_t call = i, m = 0;
            while (call + 1 < k.size() && call < i + 20 && k[call].op != CALL) { if (name(call, ATTRIBUTE_EVAL, "race_map_view_mode") && k[call - 1].op == VARIABLE_EVAL) m = call - 1; call++; }
            if (k[call].op != CALL || k[call].arg != 6 || k[call + 1].op != POP || !m || k[call - 1].op != INT_CONST) continue;
            if (other && !begin) { begin = i; begin_end = call; mode = m; }
            if (own) {
                last = call + 1;
                for (size_t j = i + 2; j < call; j++) if (k[j].op == VARIABLE_EVAL && s.is(k[j].syms[0], "MapClip") && !name(j, VARIABLE_EVAL, "ComCar", 1)) map = j;
            }
        }
        if (!append || !copy || !show || !begin || !map || !last || last < begin_end) continue;

        Code c;
        memcpy(&c.line, s.b + k[last].at, 4);
        const auto same = [&](size_t i) { c.put(s.b + k[i].at, k[i].end - k[i].at); c.count++; };
        for (size_t i = append; i < append + 3; i++) same(i);
        same(map); same(copy); same(copy + 1);
        c.op(CALL, 2); c.op(POP);
        for (size_t i = show; i < show + 4; i++) same(i);
        for (size_t i = begin; i < begin_end - 1; i++)
            if (i == mode) c.op(INT_CONST, 3);
            else if (i != mode + 1) same(i);
        c.op(INT_CONST, 0);
        same(begin_end); c.op(POP);

        for (size_t gi = 0; gi < s.fns.size(); gi++) {
            const auto& g = s.fns[gi].ins;
            for (size_t i = 0; i + 2 < g.size(); i++) {
                if (g[i].op != STATIC_DEFINE || !s.is((uint32_t)g[i].arg, "sLayoutSD")) continue;
                size_t end = i + 1;
                while (end < g.size() && !(g[end].op == VARIABLE_PUSH && s.is(g[end].syms[0], "sLayoutSD"))) end++;
                if (end + 1 >= g.size() || g[end + 1].op != ASSIGN_POP) break;
                const size_t room = g[end].at - g[i + 1].at, need = c.out.size() + 9;
                Code less;
                memcpy(&less.line, s.b + g[i + 1].at, 4);
                const std::vector<uint8_t> text(s.b + g[i].at + 5, s.b + g[i].end);
                if (room < need || !fill(less, room - need, (int)(i + 1), text)) break;
                less.op(ARRAY_CONST, 0);
                const Edit both[2] = { { gi, i + 1, end - i - 1, &less }, { fi, last + 1, 0, &c } };
                return apply(s, both);
            }
        }
    }
    return 0;
}

bool wanted(const char* name) { const char* e = getenv(name); return !(e && e[0] == '0'); }
bool has(const uint8_t* file, size_t size, const char* text) {
    const size_t k = strlen(text);
    for (const uint8_t* p = file; p + k <= file + size;) {
        const uint8_t* q = (const uint8_t*)memchr(p, text[0], (size_t)(file + size - p) - k + 1);
        if (!q) return false;
        if (!memcmp(q, text, k)) return true;
        p = q + 1;
    }
    return false;
}
}

size_t gt5p_script_length(std::vector<uint8_t>& data, bool (*more)(void*), void* arg) {
    Script s(data.data(), data.size(), &data, more, arg);
    return s.ok ? s.p : 0;
}

int gt5p_script_patch(uint8_t* file, size_t size) {
    if (size < 64 || memcmp(file, "ADCH012", 8)) return 0;
    const bool tires = wanted("GT5P_PIT_KEEP_TIRES") && has(file, size, "getHavingTireList") && has(file, size, "get_tire_list");
    const bool map = s_two.load() && has(file, size, "sLayoutSD") && has(file, size, "race_map_view_mode");
    if (!tires && !map) return 0;
    Script s(file, size);
    if (!s.ok) { fprintf(stderr, "[script] a race script of %zu bytes was not understood: left as it is\n", size); return 0; }
    int done = 0;
    if (map) {
        done = second_map(s);
        if (done) s_has_two.store(true);
        fprintf(stderr, "[script] a second map with the whole track: %s\n", done ? "yes" : "no place for it found");
    }
    if (tires) {
        Script now(file, size);                      /* the map has moved things */
        const int lists = now.ok ? keep_tires(now) : 0;
        fprintf(stderr, "[script] pit stops can keep the tires: %d lists of %zu functions\n", lists, now.fns.size());
        done += lists;
    }
    return done;
}

bool gt5p_script_patch_wanted(void) { return s_two.load() || wanted("GT5P_PIT_KEEP_TIRES"); }
void gt5p_script_second_map(bool on) { s_two.store(on); }
bool gt5p_script_has_second_map(void) { return s_has_two.load(); }
