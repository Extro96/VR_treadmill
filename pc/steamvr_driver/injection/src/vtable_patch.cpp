#include "treadmill_driver/vtable_patch.hpp"

#include <atomic>
#include <cstdint>

#if defined(_WIN32)
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static_assert(sizeof(void*) == 8, "vtable interposition is implemented for x86-64 only");

namespace treadmill_driver {
namespace {

bool write_slot(void** slot, void* value) noexcept {
#if defined(_WIN32)
    DWORD old_protect = 0;
    if (VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old_protect) == 0) {
        return false;
    }
    InterlockedExchangePointer(slot, value);
    DWORD ignored = 0;
    (void)VirtualProtect(slot, sizeof(void*), old_protect, &ignored);
    return true;
#else
    const long page_size = sysconf(_SC_PAGESIZE);
    if (page_size <= 0) {
        return false;
    }
    const std::uintptr_t page_mask = ~static_cast<std::uintptr_t>(page_size - 1);
    const std::uintptr_t begin = reinterpret_cast<std::uintptr_t>(slot) & page_mask;
    const std::uintptr_t end = (reinterpret_cast<std::uintptr_t>(slot) + sizeof(void*) - 1) & page_mask;
    const std::size_t length = static_cast<std::size_t>(end - begin) + static_cast<std::size_t>(page_size);
    void* const page = reinterpret_cast<void*>(begin);
    if (mprotect(page, length, PROT_READ | PROT_WRITE) != 0) {
        return false;
    }
    __atomic_store_n(slot, value, __ATOMIC_SEQ_CST);
    // Vtables live in read-only (RELRO) memory: put that protection back.
    (void)mprotect(page, length, PROT_READ);
    return true;
#endif
}

void* read_slot(void** slot) noexcept {
#if defined(_WIN32)
    return *static_cast<void* volatile*>(slot);
#else
    return __atomic_load_n(slot, __ATOMIC_SEQ_CST);
#endif
}

} // namespace

bool patch_vtable_slot(void** vtable, std::size_t index, void* replacement, VtableSlotPatch& patch) noexcept {
    patch = VtableSlotPatch{};
    if (vtable == nullptr || replacement == nullptr) {
        return false;
    }
    void** const slot = vtable + index;
    void* const current = read_slot(slot);
    if (current == nullptr || current == replacement) {
        return false;
    }
    if (!write_slot(slot, replacement)) {
        return false;
    }
    patch.slot = slot;
    patch.original = current;
    patch.replacement = replacement;
    patch.installed = true;
    return true;
}

bool restore_vtable_slot(VtableSlotPatch& patch) noexcept {
    if (!patch.installed) {
        return true;
    }
    if (read_slot(patch.slot) != patch.replacement) {
        // Someone patched over us: restoring would drop their hook. Leave it.
        return false;
    }
    if (!write_slot(patch.slot, patch.original)) {
        return false;
    }
    patch.installed = false;
    return true;
}

} // namespace treadmill_driver
