// Safety.hpp
// ---------------------------------------------------------------------------
// The ONLY sanctioned way to touch game memory. Every read/write proves the
// whole span is mapped, non-null, and aligned before dereferencing. On any
// failed check the caller must fall through to the original game behaviour and
// touch nothing — that is what keeps this crash-free (no Android SIGSEGV).
// ---------------------------------------------------------------------------
#pragma once
#include <cstdint>
#include <cstring>
#include "KittyMemory/KittyMemory.hpp"   // MJ0x/KittyMemory

namespace wb {

// True only if [p, p+len) lies inside a currently-readable mapping.
inline bool addrReadable(const void* p, size_t len) {
    if (!p) return false;
    uintptr_t a = reinterpret_cast<uintptr_t>(p);
    if (a < 0x1000) return false;          // null-page guard
    if (a & 0x3)   return false;           // require 4-byte alignment for our reads
    const void* last = reinterpret_cast<const void*>(a + len - 1);
    return KittyMemory::getAddressMap(p).isValid() &&
           KittyMemory::getAddressMap(last).isValid();
}

template <typename T>
inline bool safeRead(uintptr_t obj, uintptr_t off, T& out) {
    const void* p = reinterpret_cast<const void*>(obj + off);
    if (!addrReadable(p, sizeof(T))) return false;
    std::memcpy(&out, p, sizeof(T));       // memcpy: no strict-aliasing / unaligned UB
    return true;
}

template <typename T>
inline bool safeWrite(uintptr_t obj, uintptr_t off, const T& val) {
    void* p = reinterpret_cast<void*>(obj + off);
    if (!addrReadable(p, sizeof(T))) return false;
    std::memcpy(p, &val, sizeof(T));
    return true;
}

} // namespace wb
