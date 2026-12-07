#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstddef>
#include <mutex>

namespace amsmtc {

/// Minimal COM vtable slot patcher with safe restoration on unload.
/// Compiled with /guard:cf, replacement functions in this DLL are valid CFG indirect call targets.
class VtableSlotHook {
public:
    bool Install(void* comObject, std::size_t slotIndex, void* detour) noexcept {
        std::lock_guard lock(mutex_);
        if (slot_ != nullptr || !comObject || !detour) return false;
        void** vtable = *reinterpret_cast<void***>(comObject);
        if (!vtable) return false;

        void** targetSlot = &vtable[slotIndex];
        DWORD oldProtect = 0;
        if (!VirtualProtect(targetSlot, sizeof(void*), PAGE_READWRITE, &oldProtect)) {
            return false;
        }
        original_ = *targetSlot;
        if (original_ == detour) {
            VirtualProtect(targetSlot, sizeof(void*), oldProtect, &oldProtect);
            return false;
        }
        InterlockedExchangePointer(targetSlot, detour);
        VirtualProtect(targetSlot, sizeof(void*), oldProtect, &oldProtect);
        slot_ = targetSlot;
        return true;
    }

    void Uninstall() noexcept {
        std::lock_guard lock(mutex_);
        if (!slot_ || !original_) return;
        DWORD oldProtect = 0;
        if (VirtualProtect(slot_, sizeof(void*), PAGE_READWRITE, &oldProtect)) {
            InterlockedExchangePointer(slot_, original_);
            VirtualProtect(slot_, sizeof(void*), oldProtect, &oldProtect);
        }
        slot_ = nullptr;
        original_ = nullptr;
    }

    template <typename Fn>
    Fn Original() const noexcept {
        return reinterpret_cast<Fn>(original_);
    }

    bool IsInstalled() const noexcept { return slot_ != nullptr; }

private:
    std::mutex mutex_;
    void** slot_ = nullptr;
    void* original_ = nullptr;
};

} // namespace amsmtc
