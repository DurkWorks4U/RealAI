// AIDecision.hpp
// ---------------------------------------------------------------------------
// Self-contained (no game/llama deps) glue between the fast hook thread and the
// slow inference worker: the intent vocabulary, the per-actor decision cache,
// and the bounded request queue.
// ---------------------------------------------------------------------------
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <mutex>
#include <condition_variable>
#include <deque>
#include <unordered_map>

namespace wb {

// The complete action vocabulary the model may choose from. Kept tiny on
// purpose so a 1–3B on-device model is reliable (and so a GBNF grammar can
// enumerate it — see LlamaBridge.cpp).
enum class Intent : uint8_t {
    NONE, WANDER, ATTACK, FLEE, SEEK_FOOD, SOCIALIZE, GUARD, HEAL
};

// A cached decision for one actor, valid until `expiresAt` (game seconds).
struct ActorDecision {
    Intent   intent    = Intent::NONE;
    double   expiresAt = 0.0;
    char     mood[24]  = {0};   // flavour only
};

// A cheap snapshot of an actor, captured on the hook thread and handed to the
// worker. Never holds a raw game pointer (the actor may be freed before the
// worker runs) — only plain values plus the stable hashcode.
struct Snapshot {
    uint32_t hash     = 0;
    int      hp       = 0;
    float    x        = 0.f;
    float    y        = 0.f;
    bool     fighting = false;
};

// ── Decision cache: hook reads, worker writes ──────────────────────────────
class DecisionStore {
public:
    static DecisionStore& get() { static DecisionStore s; return s; }
    bool lookup(uint32_t h, ActorDecision& out) {
        std::lock_guard<std::mutex> lk(m_);
        auto it = map_.find(h);
        if (it == map_.end()) return false;
        out = it->second; return true;
    }
    void set(uint32_t h, const ActorDecision& d) {
        std::lock_guard<std::mutex> lk(m_);
        map_[h] = d;
    }
private:
    std::mutex m_;
    std::unordered_map<uint32_t, ActorDecision> map_;
};

// ── Request queue: hook pushes snapshots, worker pops them ──────────────────
class SnapshotQueue {
public:
    static SnapshotQueue& get() { static SnapshotQueue s; return s; }

    // Non-blocking; drops the snapshot if the backlog is full (worker is behind).
    void push(const Snapshot& s) {
        {
            std::lock_guard<std::mutex> lk(m_);
            if (q_.size() >= kMaxBacklog) return;
            q_.push_back(s);
        }
        cv_.notify_one();
    }
    // Blocks until at least one snapshot is available, then returns one.
    Snapshot popWait() {
        std::unique_lock<std::mutex> lk(m_);
        cv_.wait(lk, [this]{ return !q_.empty(); });
        Snapshot s = q_.front(); q_.pop_front();
        return s;
    }
private:
    static constexpr size_t kMaxBacklog = 32;
    std::mutex m_;
    std::condition_variable cv_;
    std::deque<Snapshot> q_;
};

// Entry point implemented in LlamaBridge.cpp; started as a detached thread.
void LlamaWorkerLoop(std::string modelPath);

} // namespace wb
