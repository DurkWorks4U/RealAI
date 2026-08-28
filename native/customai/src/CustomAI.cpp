// CustomAI.cpp
// ---------------------------------------------------------------------------
// The fast side. Hooks Actor::b6_updateAI, applies the cached intent every
// frame via the game's own behaviour verbs, and enqueues (non-blocking)
// snapshots for the inference worker. Never blocks; always falls through to the
// original AI on any doubt.
// ---------------------------------------------------------------------------
#include <cstdint>
#include <ctime>
#include <string>
#include <thread>
#include <unistd.h>
#include <pthread.h>
#include <android/log.h>

#include "Dobby/dobby.h"
#include "KittyMemory/KittyMemory.hpp"

#include "GameBindings.hpp"
#include "Safety.hpp"
#include "AIDecision.hpp"

#define LOG_TAG "CustomAI"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

using namespace wb;

// ── EDIT ME: where the GGUF model lives on the device ──────────────────────
static const char* kModelPath =
    "/sdcard/Android/data/com.your.worldbox/files/wb_ai_model.gguf";

// ── Resolved once at init ──────────────────────────────────────────────────
static uintptr_t       g_base            = 0;
static b6_updateAI_t   orig_b6_updateAI  = nullptr;
static tryToAttack_t   game_tryToAttack  = nullptr;
static makeWait_t      game_makeWait     = nullptr;
static addForce_t      game_addForce     = nullptr;
static restoreHealth_t game_restoreHealth= nullptr;

// ── Small game-facing helpers ──────────────────────────────────────────────

// Monotonic seconds. Good enough for TTLs. If you want decisions to pause when
// the game is paused, bind this to WorldBox's own sim clock instead.
double GameNow() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

// Selection budget: only "favorite" units get an LLM brain, so cost/heat stay
// bounded and the other ~hundreds of actors keep vanilla AI. (ActorData.favorite)
static bool ActorIsLLMControlled(uintptr_t actor) {
    uintptr_t data = 0;
    if (!safeRead(actor, OFF_data, data) || !addrReadable((void*)data, 0x110))
        return false;
    uint8_t fav = 0;
    return safeRead(data, OFF_actordata_favorite, fav) && fav != 0;
}

// Build a snapshot from live fields and hand it to the worker. Non-blocking.
static void EnqueueDecisionRequest(uintptr_t actor, uint32_t hash) {
    Snapshot s{}; s.hash = hash;
    uintptr_t baseData = 0;
    if (safeRead(actor, OFF_base_data, baseData) && addrReadable((void*)baseData, 0x60))
        safeRead(baseData, OFF_data_health, s.hp);
    Vector3 pos{};
    if (safeRead(actor, OFF_curTransformPos, pos)) { s.x = pos.x; s.y = pos.y; }
    // `fighting` left false here; wire to Actor::isFighting() (RVA 0x1B1BC60) if desired.
    SnapshotQueue::get().push(s);
}

// ── The hook ────────────────────────────────────────────────────────────────
static void my_b6_updateAI(void* __this, float pElapsed, void* method) {
    uintptr_t actor = reinterpret_cast<uintptr_t>(__this);

    if (!addrReadable(__this, ACTOR_STRUCT_SPAN))
        return orig_b6_updateAI(__this, pElapsed, method);

    uint8_t destroyed = 1, alive = 0;
    if (!safeRead(actor, OFF_object_destroyed, destroyed) || destroyed ||
        !safeRead(actor, OFF_alive, alive) || !alive)
        return orig_b6_updateAI(__this, pElapsed, method);

    if (!ActorIsLLMControlled(actor))
        return orig_b6_updateAI(__this, pElapsed, method);

    int hash = 0;
    safeRead(actor, OFF_hashcode, hash);
    uint32_t uhash = static_cast<uint32_t>(hash);

    ActorDecision d;
    bool have = DecisionStore::get().lookup(uhash, d);
    if (!have || GameNow() >= d.expiresAt)
        EnqueueDecisionRequest(actor, uhash);   // async refresh

    if (have) {
        switch (d.intent) {
            case Intent::ATTACK: {
                uintptr_t tgt = 0;
                if (game_tryToAttack &&
                    safeRead(actor, OFF_beh_actor_target, tgt) &&
                    addrReadable((void*)tgt, 0x100))
                    game_tryToAttack(__this, (void*)tgt, true, nullptr);
                break;
            }
            case Intent::FLEE:
                if (game_addForce) game_addForce(__this, -1.0f, 0.0f, 0.0f, nullptr);
                break;
            case Intent::HEAL:
                if (game_restoreHealth) game_restoreHealth(__this, 2, nullptr);
                break;
            case Intent::SOCIALIZE:
                if (game_makeWait) game_makeWait(__this, 2.0f, nullptr);
                break;
            default: break;   // WANDER / SEEK_FOOD / GUARD → let vanilla movement carry it
        }
    }

    orig_b6_updateAI(__this, pElapsed, method);   // never starve the real AI
}

// ── Install ─────────────────────────────────────────────────────────────────
static void* init_thread(void*) {
    for (int i = 0; i < 400 && g_base == 0; ++i) {          // wait up to ~40s
        g_base = KittyMemory::getMapModule(IL2CPP_LIB).startAddress;
        if (g_base) break;
        usleep(100 * 1000);
    }
    if (!g_base) { LOGE("%s never mapped; aborting", IL2CPP_LIB); return nullptr; }
    LOGI("%s base = %p", IL2CPP_LIB, (void*)g_base);

    game_tryToAttack   = (tryToAttack_t)  (g_base + RVA_tryToAttack);
    game_makeWait      = (makeWait_t)     (g_base + RVA_makeWait);
    game_addForce      = (addForce_t)     (g_base + RVA_addForce);
    game_restoreHealth = (restoreHealth_t)(g_base + RVA_restoreHealth);

    void* target = (void*)(g_base + RVA_b6_updateAI);
    if (DobbyHook(target, (dobby_dummy_func_t)my_b6_updateAI,
                  (dobby_dummy_func_t*)&orig_b6_updateAI) == 0)
        LOGI("hooked b6_updateAI @ %p", target);
    else
        LOGE("DobbyHook failed @ %p", target);

    std::thread(LlamaWorkerLoop, std::string(kModelPath)).detach();
    return nullptr;
}

__attribute__((constructor))
static void OnLoad() {
    LOGI("libCustomAI.so loaded (pid=%d)", getpid());
    pthread_t t;
    pthread_create(&t, nullptr, init_thread, nullptr);
    pthread_detach(t);
}
