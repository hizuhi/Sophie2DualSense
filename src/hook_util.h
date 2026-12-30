#pragma once
#include <cstdint>
#include <cstring>
#include <vector>
#include <windows.h>

namespace s2ds {

struct VTablePatch {
    void** slotAddr = nullptr;
    void* origFn = nullptr;
    void* hookFn = nullptr;
    bool installed = false;

    bool Install(uintptr_t moduleBase, uintptr_t vtableRva, size_t slotIndex, void* detour, void** outOrig) {
        if (installed) return true;
        slotAddr = reinterpret_cast<void**>(moduleBase + vtableRva + slotIndex * sizeof(void*));
        DWORD oldProt = 0;
        if (!VirtualProtect(slotAddr, sizeof(void*), PAGE_READWRITE, &oldProt)) {
            return false;
        }
        origFn = InterlockedExchangePointer(slotAddr, detour);
        VirtualProtect(slotAddr, sizeof(void*), oldProt, &oldProt);
        if (outOrig) *outOrig = origFn;
        hookFn = detour;
        installed = true;
        return true;
    }

    void Uninstall() {
        if (!installed || !slotAddr || !origFn) return;
        DWORD oldProt = 0;
        if (VirtualProtect(slotAddr, sizeof(void*), PAGE_READWRITE, &oldProt)) {
            InterlockedExchangePointer(slotAddr, origFn);
            VirtualProtect(slotAddr, sizeof(void*), oldProt, &oldProt);
        }
        installed = false;
    }
};

// Minimal, crystal-clear x64 inline hook for verified MSVC function prologues.
// Allocates a trampoline within +-1.8GB so a single 5-byte E9 rel32 jump suffices
// (and supports clean rip-relative relocation when needed, or exact stolen-byte count).
struct InlineHook {
    uint8_t* target = nullptr;
    uint8_t* tramp = nullptr;
    size_t stolenLen = 0;
    uint8_t origBytes[32]{};
    bool installed = false;

    static uint8_t* AllocNear(uintptr_t targetAddr, size_t sz) {
        SYSTEM_INFO si{};
        GetSystemInfo(&si);
        uintptr_t gran = si.dwAllocationGranularity;
        uintptr_t minAddr = (targetAddr > 0x70000000ull) ? (targetAddr - 0x70000000ull) : gran;
        uintptr_t maxAddr = targetAddr + 0x70000000ull;

        for (uintptr_t step = gran; step < 0x70000000ull; step += gran * 16) {
            for (int dir = 0; dir < 2; ++dir) {
                uintptr_t cand = (dir == 0) ? ((targetAddr - step) & ~(gran - 1)) : ((targetAddr + step) & ~(gran - 1));
                if (cand < minAddr || cand > maxAddr) continue;
                void* p = VirtualAlloc(reinterpret_cast<void*>(cand), sz, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
                if (p) return reinterpret_cast<uint8_t*>(p);
            }
        }
        return nullptr;
    }

    // Install inline hook after verifying expectedPrologue matches target[0..verifyLen-1].
    // stolenBytes must fall cleanly on an instruction boundary (>= 5 bytes) and contain no RIP-relative insns
    // (or pass ripFixupOffset >= 0 to auto-relocate a single 4-byte RIP-relative disp32 inside stolenBytes!).
    bool Install(uintptr_t targetAddr, const uint8_t* expectedPrologue, size_t verifyLen,
                 size_t stolenBytes, void* detour, void** outOrig, int ripFixupOffset = -1, int ripInsnEnd = -1) {
        if (installed || stolenBytes < 5 || stolenBytes > sizeof(origBytes)) return false;
        target = reinterpret_cast<uint8_t*>(targetAddr);
        if (expectedPrologue && verifyLen > 0) {
            if (std::memcmp(target, expectedPrologue, verifyLen) != 0) {
                return false;
            }
        }

        // Trampoline layout (64 bytes):
        // [0..stolenBytes-1]: stolen original instructions (with optional RIP disp32 relocated)
        // [stolenBytes..+13]: FF 25 00 00 00 00 <8-byte addr of target + stolenBytes>
        // [48..61]          : relay stub -> FF 25 00 00 00 00 <8-byte addr of detour>
        tramp = AllocNear(targetAddr, 64);
        if (!tramp) return false;

        stolenLen = stolenBytes;
        std::memcpy(origBytes, target, stolenBytes);
        std::memcpy(tramp, target, stolenBytes);

        if (ripFixupOffset >= 0 && ripInsnEnd > ripFixupOffset + 3 && size_t(ripInsnEnd) <= stolenBytes) {
            int32_t oldDisp = 0;
            std::memcpy(&oldDisp, tramp + ripFixupOffset, 4);
            uintptr_t absTarget = targetAddr + uintptr_t(ripInsnEnd) + intptr_t(oldDisp);
            intptr_t newDisp = intptr_t(absTarget) - intptr_t(reinterpret_cast<uintptr_t>(tramp) + uintptr_t(ripInsnEnd));
            if (newDisp < INT32_MIN || newDisp > INT32_MAX) {
                VirtualFree(tramp, 0, MEM_RELEASE);
                tramp = nullptr;
                return false;
            }
            int32_t nd = int32_t(newDisp);
            std::memcpy(tramp + ripFixupOffset, &nd, 4);
        }

        // Jump back to target + stolenBytes
        uint8_t* jb = tramp + stolenBytes;
        jb[0] = 0xFF; jb[1] = 0x25;
        jb[2] = jb[3] = jb[4] = jb[5] = 0x00;
        uintptr_t resumeAddr = targetAddr + stolenBytes;
        std::memcpy(jb + 6, &resumeAddr, 8);

        // Relay jump to detour at tramp + 48
        uint8_t* relay = tramp + 48;
        relay[0] = 0xFF; relay[1] = 0x25;
        relay[2] = relay[3] = relay[4] = relay[5] = 0x00;
        uintptr_t detourAddr = reinterpret_cast<uintptr_t>(detour);
        std::memcpy(relay + 6, &detourAddr, 8);

        intptr_t rel = intptr_t(reinterpret_cast<uintptr_t>(relay)) - intptr_t(targetAddr + 5);
        if (rel < INT32_MIN || rel > INT32_MAX) {
            VirtualFree(tramp, 0, MEM_RELEASE);
            tramp = nullptr;
            return false;
        }

        DWORD oldProt = 0;
        if (!VirtualProtect(target, stolenBytes, PAGE_EXECUTE_READWRITE, &oldProt)) {
            VirtualFree(tramp, 0, MEM_RELEASE);
            tramp = nullptr;
            return false;
        }

        target[0] = 0xE9;
        int32_t rel32 = int32_t(rel);
        std::memcpy(target + 1, &rel32, 4);
        for (size_t i = 5; i < stolenBytes; ++i) target[i] = 0x90;

        VirtualProtect(target, stolenBytes, oldProt, &oldProt);
        FlushInstructionCache(GetCurrentProcess(), target, stolenBytes);
        FlushInstructionCache(GetCurrentProcess(), tramp, 64);

        if (outOrig) *outOrig = tramp;
        installed = true;
        return true;
    }

    void Uninstall() {
        if (!installed || !target) return;
        DWORD oldProt = 0;
        if (VirtualProtect(target, stolenLen, PAGE_EXECUTE_READWRITE, &oldProt)) {
            std::memcpy(target, origBytes, stolenLen);
            VirtualProtect(target, stolenLen, oldProt, &oldProt);
            FlushInstructionCache(GetCurrentProcess(), target, stolenLen);
        }
        installed = false;
    }
};

} // namespace s2ds
