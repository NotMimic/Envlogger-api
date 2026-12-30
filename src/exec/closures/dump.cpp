// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/closures/common.h"

#include "Luau/BytecodeUtils.h"

#include "lobject.h"
#include "lstate.h"
#include "ltable.h"

#include <algorithm>
#include <cstring>

namespace rbx::exec::closures {
namespace {

constexpr size_t kMaxDump = 256u << 20;

struct Dump {
    std::string out;
    std::vector<const Proto*> protos;
    std::unordered_map<const Proto*, uint32_t> numbers;
    std::vector<const TString*> texts;
    std::unordered_map<const TString*, uint32_t> textNumbers;

    void byte(int value) { out += char(value); }
    void raw(const void* data, size_t size) { out.append(static_cast<const char*>(data), size); }
    void var(uint32_t value) {
        do {
            byte(int(value & 127) | (value > 127 ? 128 : 0));
            value >>= 7;
        } while (value);
    }
    uint32_t text(const TString* s) {
        if (!s)
            return 0;
        auto [it, added] = textNumbers.emplace(s, uint32_t(texts.size()) + 1);
        if (added)
            texts.push_back(s);
        return it->second;
    }

    void collect(const Proto* p) {
        if (!numbers.emplace(p, uint32_t(protos.size())).second)
            return;
        protos.push_back(p);
        text(p->debugname);
        for (int i = 0; i < p->sizek; ++i)
            if (ttisstring(&p->k[i]))
                text(tsvalue(&p->k[i]));
            else if (ttisfunction(&p->k[i]) && !clvalue(&p->k[i])->isC)
                collect(clvalue(&p->k[i])->l.p);
        for (int i = 0; i < p->sizeupvalues; ++i)
            text(p->upvalues[i]);
        for (int i = 0; i < p->sizelocvars; ++i)
            text(p->locvars[i].varname);
        for (int i = 0; i < p->sizep; ++i)
            collect(p->p[i]);
    }

// LeakD Env Logger
    static int opcode(const Proto* p, int pc) {
        return p->debuginsn ? p->debuginsn[pc] : LUAU_INSN_OP(p->code[pc]);
    }

    void constant(const Proto* p, int index, const std::unordered_map<int, uint32_t>& imports) {
        if (auto import = imports.find(index); import != imports.end()) {
            byte(LBC_CONSTANT_IMPORT);
            raw(&import->second, 4);
            return;
        }
        const TValue* k = &p->k[index];
        switch (ttype(k)) {
        case LUA_TBOOLEAN:
            byte(LBC_CONSTANT_BOOLEAN);
            byte(bvalue(k));
            break;
        case LUA_TNUMBER: {
            const double n = nvalue(k);
            byte(LBC_CONSTANT_NUMBER);
            raw(&n, sizeof n);
            break;
        }
        case LUA_TVECTOR: {
            float v[4] = {};
            std::memcpy(v, vvalue(k), sizeof(float) * LUA_VECTOR_SIZE);
            byte(LBC_CONSTANT_VECTOR);
            raw(v, sizeof v);
            break;
        }
        case LUA_TSTRING:
            byte(LBC_CONSTANT_STRING);
            var(text(tsvalue(k)));
            break;
        case LUA_TTABLE: {
            std::vector<uint32_t> keys;
            for (int i = 0; i < p->sizek; ++i)
                if (ttisstring(&p->k[i]) && !ttisnil(luaH_getstr(hvalue(k), tsvalue(&p->k[i]))))
                    keys.push_back(uint32_t(i));
            byte(LBC_CONSTANT_TABLE);
            var(uint32_t(keys.size()));
            for (uint32_t key : keys)
                var(key);
            break;
        }
        case LUA_TFUNCTION:
            if (auto child = clvalue(k)->isC ? numbers.end() : numbers.find(clvalue(k)->l.p); child != numbers.end()) {
                byte(LBC_CONSTANT_CLOSURE);
                var(child->second);
                break;
            }
            [[fallthrough]];
        default: byte(LBC_CONSTANT_NIL);
        }
    }

// by LeakD
    void function(const Proto* p) {
        for (int value : {int(p->maxstacksize), int(p->numparams), int(p->nups), int(p->is_vararg), int(p->flags)})
            byte(value);
        var(uint32_t(p->typeinfo ? p->sizetypeinfo : 0));
        if (p->typeinfo)
            raw(p->typeinfo, size_t(p->sizetypeinfo));

        std::unordered_map<int, uint32_t> imports;
        var(uint32_t(p->sizecode));
        for (int pc = 0; pc < p->sizecode;) {
            const int op = opcode(p, pc), length = std::max(1, Luau::getOpLength(LuauOpcode(op)));
            const Instruction encoded = (p->code[pc] & ~0xffu) | (uint32_t(op) * 227 & 0xff);
            raw(&encoded, 4);
            for (int i = 1; i < length && pc + i < p->sizecode; ++i)
                raw(&p->code[pc + i], 4);
            if (op == LOP_GETIMPORT && pc + 1 < p->sizecode)
                imports[LUAU_INSN_D(p->code[pc])] = p->code[pc + 1];
            pc += length;
        }
        var(uint32_t(p->sizek));
        for (int i = 0; i < p->sizek; ++i)
            constant(p, i, imports);
        var(uint32_t(p->sizep));
        for (int i = 0; i < p->sizep; ++i)
            var(numbers[p->p[i]]);

        var(uint32_t(p->linedefined));
        var(text(p->debugname));
        byte(p->lineinfo != nullptr);
        if (p->lineinfo) {
            byte(p->linegaplog2);
            for (int i = 0; i < p->sizecode; ++i)
                byte(p->lineinfo[i] - (i ? p->lineinfo[i - 1] : 0));
            for (int i = 0; i <= (p->sizecode - 1) >> p->linegaplog2; ++i) {
                const int step = p->abslineinfo[i] - (i ? p->abslineinfo[i - 1] : 0);
                raw(&step, sizeof step);
            }
        }
        byte(0);
    }
};

}

std::string dumpProto(const Proto* proto) {
    Dump dump;
    dump.collect(proto);
    dump.byte(5);
    dump.byte(2);
    dump.var(uint32_t(dump.texts.size()));
    for (const TString* text : dump.texts) {
        dump.var(text->len);
        dump.raw(getstr(text), text->len);
    }
    dump.var(uint32_t(dump.protos.size()));
    for (size_t i = 0; i < dump.protos.size() && dump.out.size() < kMaxDump; ++i)
        dump.function(dump.protos[i]);
    dump.var(0);
    return std::move(dump.out);
}

// Discord: prostone_hel - leakd.fr
}
