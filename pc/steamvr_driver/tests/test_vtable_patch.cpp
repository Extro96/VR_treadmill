// Vtable slot patching on a local polymorphic class (same mechanism as on IVRDriverInput).
#include "test_harness.hpp"
#include "treadmill_driver/vtable_patch.hpp"

using namespace treadmill_driver;

namespace {

class Interface {
public:
    virtual int first(int v) = 0;
    virtual int second(int v) = 0;
};

class Impl final : public Interface {
public:
    int first(int v) override { return v + 1; }
    int second(int v) override { return v + 2; }
};

using SecondFn = int (*)(Interface* self, int v);
void* g_original = nullptr;
int g_calls = 0;

int replacement_second(Interface* self, int v) {
    ++g_calls;
    return reinterpret_cast<SecondFn>(g_original)(self, v) * 10;
}

void test_patch_and_restore() {
    Impl impl;
    Interface* object = &impl;
    Impl other; // shares the vtable
    Interface* other_object = &other;
    CHECK_EQ(object->second(1), 3);

    VtableSlotPatch patch{};
    CHECK(patch_vtable_slot(vtable_of(object), 1, reinterpret_cast<void*>(&replacement_second), patch));
    g_original = patch.original;
    CHECK_EQ(object->second(1), 30);       // virtual call goes through the hook
    CHECK_EQ(other_object->second(2), 40); // every instance of the class
    CHECK_EQ(object->first(1), 2);         // other slots untouched
    CHECK_EQ(g_calls, 2);

    // Patching again with the same replacement is refused (no double hook).
    VtableSlotPatch again{};
    CHECK(!patch_vtable_slot(vtable_of(object), 1, reinterpret_cast<void*>(&replacement_second), again));
    CHECK(!again.installed);

    CHECK(restore_vtable_slot(patch));
    CHECK(!patch.installed);
    CHECK_EQ(object->second(1), 3);
    CHECK_EQ(g_calls, 2);
    CHECK(restore_vtable_slot(patch)); // idempotent
}

void test_rejects_null() {
    VtableSlotPatch patch{};
    CHECK(!patch_vtable_slot(nullptr, 0, reinterpret_cast<void*>(&replacement_second), patch));
    Impl impl;
    CHECK(!patch_vtable_slot(vtable_of(&impl), 0, nullptr, patch));
}

} // namespace

int main() {
    RUN(test_patch_and_restore);
    RUN(test_rejects_null);
    return test::finish("test_vtable_patch");
}
