// Replaces one entry of a C++ virtual table in the current process (x86-64 only).
//
// Used to interpose on IVRDriverInput inside vrserver: every driver loaded in the process
// calls through the same vtable, so patching it once sees every controller driver's calls.
// The replacement is a free function taking the object pointer as its first parameter, which
// matches the x86-64 calling convention of a virtual member function on both MSVC and the
// Itanium ABI (GCC/Clang). This is not valid on 32-bit Windows (thiscall).
//
// Windows: VirtualProtect; POSIX: mprotect. The pointer-sized store is atomic.
#pragma once

#include <cstddef>

namespace treadmill_driver {

struct VtableSlotPatch {
    void** slot = nullptr;
    void* original = nullptr;
    void* replacement = nullptr;
    bool installed = false;
};

// The vtable of a polymorphic object (its first pointer-sized field).
inline void** vtable_of(const void* object) noexcept {
    return *static_cast<void** const*>(object);
}

// Writes replacement into vtable[index]. If the slot already holds replacement (vtable shared
// with an earlier patch) nothing is written and installed stays false.
bool patch_vtable_slot(void** vtable, std::size_t index, void* replacement, VtableSlotPatch& patch) noexcept;

// Puts the original pointer back if the slot still holds our replacement. Returns true when
// the slot holds the original afterwards.
bool restore_vtable_slot(VtableSlotPatch& patch) noexcept;

} // namespace treadmill_driver
