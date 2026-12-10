#include "x86_detour.h"
#include <string.h>

namespace x86hook {

namespace {

static uint8_t* g_trampSlab = nullptr;
static size_t g_trampUsed = 0;
static constexpr size_t TRAMP_SLAB_SIZE = 65536;
static CRITICAL_SECTION g_hookCs;
static bool g_hookCsInit = false;

static void EnsureInit() {
    if (!g_hookCsInit) {
        InitializeCriticalSection(&g_hookCs);
        g_hookCsInit = true;
    }
    if (!g_trampSlab) {
        g_trampSlab = static_cast<uint8_t*>(
            VirtualAlloc(nullptr, TRAMP_SLAB_SIZE, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        g_trampUsed = 0;
    }
}

static uint8_t* AllocTrampoline(size_t size) {
    EnsureInit();
    size = (size + 15) & ~size_t(15);
    if (!g_trampSlab || g_trampUsed + size > TRAMP_SLAB_SIZE) return nullptr;
    uint8_t* p = g_trampSlab + g_trampUsed;
    g_trampUsed += size;
    return p;
}

static size_t DecodeModRM(const uint8_t* p, bool addr16, uint8_t* outReg = nullptr) {
    uint8_t modrm = p[0];
    uint8_t mod = (modrm >> 6) & 3;
    uint8_t reg = (modrm >> 3) & 7;
    uint8_t rm = modrm & 7;
    if (outReg) *outReg = reg;
    size_t len = 1;

    if (addr16) {
        if (mod == 0 && rm == 6) len += 2;
        else if (mod == 1) len += 1;
        else if (mod == 2) len += 2;
        return len;
    }

    if (mod == 3) return len;

    bool hasSib = (rm == 4);
    uint8_t sibBase = 0;
    if (hasSib) {
        sibBase = p[1] & 7;
        len += 1;
    }

    if (mod == 0) {
        if (rm == 5 || (hasSib && sibBase == 5)) len += 4;
    } else if (mod == 1) {
        len += 1;
    } else if (mod == 2) {
        len += 4;
    }
    return len;
}

} // namespace

size_t InstructionLength(const uint8_t* code) {
    const uint8_t* p = code;
    bool op16 = false;
    bool addr16 = false;

    // Prefixes
    for (int i = 0; i < 4; ++i) {
        uint8_t b = *p;
        if (b == 0x66) { op16 = true; ++p; }
        else if (b == 0x67) { addr16 = true; ++p; }
        else if (b == 0xF0 || b == 0xF2 || b == 0xF3 ||
                 b == 0x26 || b == 0x2E || b == 0x36 || b == 0x3E || b == 0x64 || b == 0x65) {
            ++p;
        } else {
            break;
        }
    }

    uint8_t op = *p++;
    size_t immSize = op16 ? 2 : 4;

    // 2-byte opcodes
    if (op == 0x0F) {
        uint8_t op2 = *p++;
        // Near Jcc rel32
        if (op2 >= 0x80 && op2 <= 0x8F) {
            p += immSize;
            return static_cast<size_t>(p - code);
        }
        // Single-byte 0F opcodes without ModRM
        if (op2 == 0x05 || op2 == 0x07 || op2 == 0x31 || op2 == 0x77 ||
            op2 == 0xA0 || op2 == 0xA1 || op2 == 0xA2 || op2 == 0xA8 || op2 == 0xA9 ||
            (op2 >= 0xC8 && op2 <= 0xCF)) {
            return static_cast<size_t>(p - code);
        }
        // ModRM + imm8
        if (op2 == 0x70 || op2 == 0x71 || op2 == 0x72 || op2 == 0x73 ||
            op2 == 0xA4 || op2 == 0xAC || op2 == 0xBA || op2 == 0xC2 ||
            op2 == 0xC4 || op2 == 0xC5 || op2 == 0xC6) {
            p += DecodeModRM(p, addr16) + 1;
            return static_cast<size_t>(p - code);
        }
        // Most other 0F opcodes take ModRM (0F 10..1F, 28..2F, 40..4F, 50..7F, 90..9F, A3/A5/AB/AD/AF, B0..BF, D0..FF)
        p += DecodeModRM(p, addr16);
        return static_cast<size_t>(p - code);
    }

    // 1-byte opcodes
    // ALU r/m, r and r, r/m
    if ((op & 0xC4) == 0x00 && (op & 7) < 4) {
        p += DecodeModRM(p, addr16);
        return static_cast<size_t>(p - code);
    }
    // ALU al, imm8 / eax, imm32
    if ((op & 0xC4) == 0x04) {
        p += (op & 1) ? immSize : 1;
        return static_cast<size_t>(p - code);
    }
    // Single-byte instructions: push/pop seg, inc/dec/push/pop reg, nop, xchg eax, ret, leave, int3, flags, etc.
    if ((op >= 0x40 && op <= 0x61) || (op >= 0x90 && op <= 0x99) ||
        op == 0x9B || op == 0x9C || op == 0x9D || op == 0x9E || op == 0x9F ||
        op == 0xA4 || op == 0xA5 || op == 0xA6 || op == 0xA7 ||
        op == 0xAA || op == 0xAB || op == 0xAC || op == 0xAD || op == 0xAE || op == 0xAF ||
        op == 0xC3 || op == 0xC9 || op == 0xCB || op == 0xCC || op == 0xCE || op == 0xCF ||
        op == 0x06 || op == 0x07 || op == 0x0E || op == 0x16 || op == 0x17 ||
        op == 0x1E || op == 0x1F || op == 0x27 || op == 0x2F || op == 0x37 || op == 0x3F ||
        op == 0xD7 || (op >= 0xEC && op <= 0xEF) || (op >= 0xF4 && op <= 0xFD)) {
        return static_cast<size_t>(p - code);
    }
    // ModRM only: 62, 63, 84..8F, C4, C5, D0..D3, D8..DF (x87 FPU!), FE, FF
    if (op == 0x62 || op == 0x63 || (op >= 0x84 && op <= 0x8F) ||
        op == 0xC4 || op == 0xC5 || (op >= 0xD0 && op <= 0xD3) ||
        (op >= 0xD8 && op <= 0xDF) || op == 0xFE || op == 0xFF) {
        p += DecodeModRM(p, addr16);
        return static_cast<size_t>(p - code);
    }
    // Immediate 8-bit: 6A, 70..7F (Jcc rel8), A8, B0..B7, CD, D4, D5, E0..E7, EB
    if (op == 0x6A || (op >= 0x70 && op <= 0x7F) || op == 0xA8 ||
        (op >= 0xB0 && op <= 0xB7) || op == 0xCD || op == 0xD4 || op == 0xD5 ||
        (op >= 0xE0 && op <= 0xE7) || op == 0xEB) {
        p += 1;
        return static_cast<size_t>(p - code);
    }
    // Immediate 16-bit: C2, CA
    if (op == 0xC2 || op == 0xCA) {
        p += 2;
        return static_cast<size_t>(p - code);
    }
    // ENTER imm16, imm8
    if (op == 0xC8) {
        p += 3;
        return static_cast<size_t>(p - code);
    }
    // Immediate 32/16-bit: 68, A9, B8..BF, E8 (CALL rel32), E9 (JMP rel32)
    if (op == 0x68 || op == 0xA9 || (op >= 0xB8 && op <= 0xBF) || op == 0xE8 || op == 0xE9) {
        p += immSize;
        return static_cast<size_t>(p - code);
    }
    // moffs: A0..A3
    if (op >= 0xA0 && op <= 0xA3) {
        p += addr16 ? 2 : 4;
        return static_cast<size_t>(p - code);
    }
    // ModRM + imm8: 6B, 80, 82, 83, C0, C1, C6
    if (op == 0x6B || op == 0x80 || op == 0x82 || op == 0x83 ||
        op == 0xC0 || op == 0xC1 || op == 0xC6) {
        p += DecodeModRM(p, addr16) + 1;
        return static_cast<size_t>(p - code);
    }
    // ModRM + imm32/16: 69, 81, C7
    if (op == 0x69 || op == 0x81 || op == 0xC7) {
        p += DecodeModRM(p, addr16) + immSize;
        return static_cast<size_t>(p - code);
    }
    // F6 / F7: reg 0 or 1 has immediate
    if (op == 0xF6 || op == 0xF7) {
        uint8_t reg = 0;
        p += DecodeModRM(p, addr16, &reg);
        if (reg == 0 || reg == 1) {
            p += (op == 0xF6) ? 1 : immSize;
        }
        return static_cast<size_t>(p - code);
    }
    // Far call/jmp: 9A, EA
    if (op == 0x9A || op == 0xEA) {
        p += immSize + 2;
        return static_cast<size_t>(p - code);
    }

    return 0;
}

bool Install(Detour& d, void* target, void* replacement, void** outOriginal) {
    if (!target || !replacement) return false;
    EnsureInit();
    EnterCriticalSection(&g_hookCs);

    if (d.installed) {
        LeaveCriticalSection(&g_hookCs);
        return true;
    }

    const uint8_t* src = static_cast<const uint8_t*>(target);

    // Follow hot-patch / import thunk jumps if target starts with `JMP rel32`?
    // No — patching at entry point with proper relocation is safer and preserves exact entry.
    size_t stolen = 0;
    while (stolen < 5) {
        size_t len = InstructionLength(src + stolen);
        if (len == 0 || stolen + len > sizeof(d.origBytes)) {
            LeaveCriticalSection(&g_hookCs);
            return false;
        }
        stolen += len;
    }

    // Allocate trampoline (up to 64 bytes to allow rel8 -> rel32 expansion + return JMP)
    uint8_t* tramp = AllocTrampoline(64);
    if (!tramp) {
        LeaveCriticalSection(&g_hookCs);
        return false;
    }

    memcpy(d.origBytes, src, stolen);
    d.target = target;
    d.replacement = replacement;
    d.trampoline = tramp;
    d.stolenLen = stolen;

    // Copy and relocate stolen instructions into trampoline
    size_t srcOff = 0;
    size_t dstOff = 0;
    while (srcOff < stolen) {
        const uint8_t* ins = src + srcOff;
        size_t len = InstructionLength(ins);

        if (len == 5 && (ins[0] == 0xE8 || ins[0] == 0xE9)) {
            // Relocate CALL/JMP rel32
            int32_t rel = *reinterpret_cast<const int32_t*>(ins + 1);
            uintptr_t absTarget = reinterpret_cast<uintptr_t>(ins) + 5 + rel;
            tramp[dstOff] = ins[0];
            int32_t newRel = static_cast<int32_t>(absTarget - (reinterpret_cast<uintptr_t>(tramp + dstOff) + 5));
            memcpy(tramp + dstOff + 1, &newRel, 4);
            dstOff += 5;
        } else if (len == 6 && ins[0] == 0x0F && (ins[1] >= 0x80 && ins[1] <= 0x8F)) {
            // Relocate near Jcc rel32
            int32_t rel = *reinterpret_cast<const int32_t*>(ins + 2);
            uintptr_t absTarget = reinterpret_cast<uintptr_t>(ins) + 6 + rel;
            tramp[dstOff] = 0x0F;
            tramp[dstOff + 1] = ins[1];
            int32_t newRel = static_cast<int32_t>(absTarget - (reinterpret_cast<uintptr_t>(tramp + dstOff) + 6));
            memcpy(tramp + dstOff + 2, &newRel, 4);
            dstOff += 6;
        } else if (len == 2 && ins[0] == 0xEB) {
            // Short JMP rel8 -> near JMP rel32
            int8_t rel = static_cast<int8_t>(ins[1]);
            uintptr_t absTarget = reinterpret_cast<uintptr_t>(ins) + 2 + rel;
            tramp[dstOff] = 0xE9;
            int32_t newRel = static_cast<int32_t>(absTarget - (reinterpret_cast<uintptr_t>(tramp + dstOff) + 5));
            memcpy(tramp + dstOff + 1, &newRel, 4);
            dstOff += 5;
        } else if (len == 2 && ins[0] >= 0x70 && ins[0] <= 0x7F) {
            // Short Jcc rel8 -> near Jcc rel32
            int8_t rel = static_cast<int8_t>(ins[1]);
            uintptr_t absTarget = reinterpret_cast<uintptr_t>(ins) + 2 + rel;
            tramp[dstOff] = 0x0F;
            tramp[dstOff + 1] = static_cast<uint8_t>(0x80 + (ins[0] - 0x70));
            int32_t newRel = static_cast<int32_t>(absTarget - (reinterpret_cast<uintptr_t>(tramp + dstOff) + 6));
            memcpy(tramp + dstOff + 2, &newRel, 4);
            dstOff += 6;
        } else {
            memcpy(tramp + dstOff, ins, len);
            dstOff += len;
        }
        srcOff += len;
    }

    // Append JMP back to target + stolen
    uintptr_t retAddr = reinterpret_cast<uintptr_t>(target) + stolen;
    tramp[dstOff] = 0xE9;
    int32_t retRel = static_cast<int32_t>(retAddr - (reinterpret_cast<uintptr_t>(tramp + dstOff) + 5));
    memcpy(tramp + dstOff + 1, &retRel, 4);
    dstOff += 5;

    FlushInstructionCache(GetCurrentProcess(), tramp, dstOff);

    if (outOriginal) {
        *outOriginal = tramp;
    }

    // Patch target with JMP replacement + NOP padding
    DWORD oldProt = 0;
    if (!VirtualProtect(target, stolen, PAGE_EXECUTE_READWRITE, &oldProt)) {
        LeaveCriticalSection(&g_hookCs);
        return false;
    }

    uint8_t patch[32];
    patch[0] = 0xE9;
    int32_t jmpRel = static_cast<int32_t>(
        reinterpret_cast<uintptr_t>(replacement) - (reinterpret_cast<uintptr_t>(target) + 5));
    memcpy(patch + 1, &jmpRel, 4);
    for (size_t i = 5; i < stolen; ++i) patch[i] = 0x90;

    memcpy(target, patch, stolen);
    VirtualProtect(target, stolen, oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), target, stolen);

    d.installed = true;
    LeaveCriticalSection(&g_hookCs);
    return true;
}

bool Remove(Detour& d) {
    if (!d.installed || !d.target) return false;
    EnsureInit();
    EnterCriticalSection(&g_hookCs);
    DWORD oldProt = 0;
    if (VirtualProtect(d.target, d.stolenLen, PAGE_EXECUTE_READWRITE, &oldProt)) {
        memcpy(d.target, d.origBytes, d.stolenLen);
        VirtualProtect(d.target, d.stolenLen, oldProt, &oldProt);
        FlushInstructionCache(GetCurrentProcess(), d.target, d.stolenLen);
    }
    d.installed = false;
    LeaveCriticalSection(&g_hookCs);
    return true;
}

} // namespace x86hook
