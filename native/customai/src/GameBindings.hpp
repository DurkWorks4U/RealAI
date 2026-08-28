// GameBindings.hpp
// ---------------------------------------------------------------------------
// ALL version-specific numbers live here. When WorldBox updates, re-dump the
// binary (Il2CppDumper) and change ONLY this file — nothing else references a
// raw address or field offset directly.
//
// Values below were derived from the uploaded IL2CPP dump (Dump0, arm64-v8a).
// Verify each one against your build's dump.cs before shipping; a mismatch is
// the #1 cause of crashes.
// ---------------------------------------------------------------------------
#pragma once
#include <cstdint>

namespace wb {

// Module that contains the compiled game logic.
inline constexpr const char* IL2CPP_LIB = "libil2cpp.so";

// ── Method RVAs (offset from libil2cpp.so load base) ───────────────────────
// Actor::b6_updateAI(float pElapsed)         — the per-actor AI decision step
inline constexpr uintptr_t RVA_b6_updateAI     = 0x1B1FDC0;
// Actor::tryToAttack(BaseSimObject*, bool)   — begin/continue an attack
inline constexpr uintptr_t RVA_tryToAttack     = 0x1B1D2D4;
// Actor::makeWait(float)                     — idle for N seconds
inline constexpr uintptr_t RVA_makeWait        = 0x1B1CE74;
// ActorBase::addForce(float,float,float)     — shove the actor (used for FLEE)
inline constexpr uintptr_t RVA_addForce        = 0x1997568;
// Actor::restoreHealth(int)                  — heal (used for HEAL)
inline constexpr uintptr_t RVA_restoreHealth   = 0x1B1C9E4;

// ── Field offsets ──────────────────────────────────────────────────────────
// BaseSimObject
inline constexpr uintptr_t OFF_object_destroyed = 0x68; // bool
inline constexpr uintptr_t OFF_alive            = 0x69; // bool
inline constexpr uintptr_t OFF_base_data        = 0xA8; // BaseObjectData*
inline constexpr uintptr_t OFF_curTransformPos  = 0xC0; // Vector3
inline constexpr uintptr_t OFF_hashcode         = 0xD8; // int  (stable id)
// ActorBase
inline constexpr uintptr_t OFF_beh_actor_target = 0x100;// BaseSimObject*
inline constexpr uintptr_t OFF_data             = 0x148;// ActorData*
// BaseObjectData
inline constexpr uintptr_t OFF_data_health      = 0x58; // int (current HP)
// ActorData (IS-A BaseObjectData)
inline constexpr uintptr_t OFF_actordata_favorite = 0x100; // bool ("favorite" unit)

// Conservative upper bound on the Actor object size, for span validation.
inline constexpr size_t    ACTOR_STRUCT_SPAN   = 0x400;

// ── Native signatures of the game methods above ────────────────────────────
// IL2CPP instance methods are: ret f(void* __this, args..., void* methodInfo)
typedef void (*b6_updateAI_t)(void* self, float pElapsed, void* method);
typedef bool (*tryToAttack_t)(void* self, void* target, bool doChecks, void* method);
typedef void (*makeWait_t)(void* self, float seconds, void* method);
typedef void (*addForce_t)(void* self, float x, float y, float z, void* method);
typedef void (*restoreHealth_t)(void* self, int amount, void* method);

struct Vector3 { float x, y, z; };

} // namespace wb
