#pragma once

#include <stdint.h>
#include <windows.h>

namespace x86hook {

struct Detour {
    void* target = nullptr;
    void* replacement = nullptr;
    void* trampoline = nullptr;
    uint8_t origBytes[32]{};
    size_t stolenLen = 0;
    bool installed = false;
};

// Compute length of one x86-32 instruction at `code`. Returns 0 on unsupported/error.
size_t InstructionLength(const uint8_t* code);

// Install a 5-byte E9 inline detour at `target` redirecting to `replacement`.
// Outputs callable trampoline pointer in `*outOriginal`.
bool Install(Detour& d, void* target, void* replacement, void** outOriginal);

// Restore original bytes and deactivate detour.
bool Remove(Detour& d);

} // namespace x86hook
