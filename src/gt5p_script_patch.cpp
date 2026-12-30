/* Changes to the game's own menu scripts, made in memory while a script is unpacked.
 *
 * GT5's menus and race screens are compiled scripts ("ADCH012"). gt5p_unpack.cpp has each file whole when it has unpacked
 * it, and hands it to gt5p_script_patch, which changes the copy in memory: nothing on the player's disc is touched, and a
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
 * scripts/test/script_patch.py after any change. */
#include "gt5p_script_patch.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
    uint8_t* const b;
    const size_t n;
    size_t p = 8;
    bool ok = true;
    std::vector<std::string> str;
    std::vector<Fn> fns;

    Script(uint8_t* file, size_t size) : b(file), n(size) {
        const uint32_t count = num();
        if (count > 200000) ok = false;
        for (uint32_t i = 0; ok && i < count; i++) {
            const uint32_t len = num();
            if (!ok || p + len > n) { ok = false; break; }
            str.emplace_back((const char*)b + p, len);
            p += len;
        }
        if (ok) function(0xFFFFFFFFu, 0);
    }
    uint8_t u8() { if (p >= n) { ok = false; return 0; } return b[p++]; }
    uint32_t u32() { if (p + 4 > n) { ok = false; return 0; } uint32_t v; memcpy(&v, b + p, 4); p += 4; return v; }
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
        if (count > n) { ok = false; return; }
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

int gt5p_script_patch(uint8_t* file, size_t size) {
    if (size < 64 || memcmp(file, "ADCH012", 8)) return 0;
    if (!wanted("GT5P_PIT_KEEP_TIRES") || !has(file, size, "getHavingTireList") || !has(file, size, "get_tire_list")) return 0;
    Script s(file, size);
    if (!s.ok) { fprintf(stderr, "[script] a race script of %zu bytes was not understood: left as it is\n", size); return 0; }
    const int done = keep_tires(s);
    fprintf(stderr, "[script] pit stops can keep the tires: %d lists of %zu functions\n", done, s.fns.size());
    return done;
}
