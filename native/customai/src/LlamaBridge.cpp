// LlamaBridge.cpp
// ---------------------------------------------------------------------------
// The slow side. Owns the on-device model + context on a single worker thread
// (llama.cpp contexts are NOT thread-safe). Classifies one actor snapshot at a
// time into exactly one Intent, using a GBNF grammar so a small model can only
// ever emit a legal answer. On any failure the actor keeps vanilla AI.
//
// API names below match recent (2025) llama.cpp. If your submodule is on a
// different commit, cross-check against llama.cpp/examples/simple/simple.cpp —
// e.g. llama_kv_self_clear vs llama_memory_clear,
//      llama_load_model_from_file vs llama_model_load_from_file.
// ---------------------------------------------------------------------------
#include "AIDecision.hpp"
#include "llama.h"

#include <string>
#include <vector>
#include <mutex>
#include <cstdio>
#include <android/log.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  "LlamaBridge", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "LlamaBridge", __VA_ARGS__)

using namespace wb;

// Defined in CustomAI.cpp (global scope).
double GameNow();

// The model can emit NOTHING except one of these seven words.
static const char* kIntentGrammar =
    "root ::= \"WANDER\" | \"ATTACK\" | \"FLEE\" | \"SEEK_FOOD\" | "
    "\"SOCIALIZE\" | \"GUARD\" | \"HEAL\"";

namespace {

class LlamaBrain {
public:
    bool init(const std::string& modelPath) {
        std::lock_guard<std::mutex> lk(mu_);
        ggml_backend_load_all();
        llama_backend_init();

        llama_model_params mp = llama_model_default_params();
        mp.n_gpu_layers = 0;          // pure CPU on Android
        mp.use_mmap     = true;       // page the GGUF instead of copying it all to RAM
        model_ = llama_model_load_from_file(modelPath.c_str(), mp);
        if (!model_) { LOGE("model load failed: %s", modelPath.c_str()); return false; }
        vocab_ = llama_model_get_vocab(model_);

        llama_context_params cp = llama_context_default_params();
        cp.n_ctx     = 512;
        cp.n_batch   = 512;
        cp.n_threads = 4;             // tune to the device's big-core count
        ctx_ = llama_init_from_model(model_, cp);
        if (!ctx_) { LOGE("ctx init failed"); return false; }

        LOGI("llama brain ready");
        return true;
    }

    Intent classify(const Snapshot& s) {
        std::lock_guard<std::mutex> lk(mu_);
        if (!ctx_) return Intent::WANDER;

        llama_memory_clear(llama_get_memory(ctx_), true);   // fresh, independent turn

        std::string prompt = buildPrompt(s);
        int need = -llama_tokenize(vocab_, prompt.c_str(), (int)prompt.size(),
                                   nullptr, 0, true, true);
        if (need <= 0) return Intent::WANDER;
        std::vector<llama_token> toks(need);
        if (llama_tokenize(vocab_, prompt.c_str(), (int)prompt.size(),
                           toks.data(), (int)toks.size(), true, true) < 0)
            return Intent::WANDER;

        llama_sampler* smpl =
            llama_sampler_chain_init(llama_sampler_chain_default_params());
        llama_sampler_chain_add(smpl,
            llama_sampler_init_grammar(vocab_, kIntentGrammar, "root"));
        llama_sampler_chain_add(smpl, llama_sampler_init_greedy());

        std::string out;
        llama_batch batch = llama_batch_get_one(toks.data(), (int)toks.size());
        for (int step = 0; step < 8; ++step) {
            if (llama_decode(ctx_, batch) != 0) break;
            llama_token id = llama_sampler_sample(smpl, ctx_, -1);
            if (llama_vocab_is_eog(vocab_, id)) break;
            llama_sampler_accept(smpl, id);

            char piece[64];
            int n = llama_token_to_piece(vocab_, id, piece, sizeof(piece), 0, true);
            if (n > 0) out.append(piece, n);
            batch = llama_batch_get_one(&id, 1);
            if (matchComplete(out)) break;
        }
        llama_sampler_free(smpl);
        return parseIntent(out);
    }

    ~LlamaBrain() {
        if (ctx_)   llama_free(ctx_);
        if (model_) llama_model_free(model_);
        llama_backend_free();
    }

private:
    static std::string buildPrompt(const Snapshot& s) {
        // For best quality, wrap this in the model's own chat template via
        // llama_chat_apply_template(). With the grammar clamping output, even
        // this plain instruction is safe to parse.
        char buf[512];
        std::snprintf(buf, sizeof(buf),
            "You control a character in the sandbox game WorldBox.\n"
            "State: hp=%d, position=(%.0f,%.0f), fighting=%s.\n"
            "Pick the single best action. Low hp -> FLEE or HEAL; "
            "under attack -> ATTACK or FLEE.\n"
            "Answer with exactly one of: WANDER ATTACK FLEE SEEK_FOOD "
            "SOCIALIZE GUARD HEAL\nAction: ",
            s.hp, s.x, s.y, s.fighting ? "true" : "false");
        return std::string(buf);
    }
    static bool matchComplete(const std::string& o) {
        static const char* W[] = {"WANDER","ATTACK","FLEE","SEEK_FOOD",
                                  "SOCIALIZE","GUARD","HEAL"};
        for (auto w : W) if (o.find(w) != std::string::npos) return true;
        return false;
    }
    static Intent parseIntent(const std::string& o) {
        if (o.find("ATTACK")    != std::string::npos) return Intent::ATTACK;
        if (o.find("FLEE")      != std::string::npos) return Intent::FLEE;
        if (o.find("SEEK_FOOD") != std::string::npos) return Intent::SEEK_FOOD;
        if (o.find("SOCIALIZE") != std::string::npos) return Intent::SOCIALIZE;
        if (o.find("GUARD")     != std::string::npos) return Intent::GUARD;
        if (o.find("HEAL")      != std::string::npos) return Intent::HEAL;
        return Intent::WANDER;
    }

    std::mutex          mu_;
    llama_model*        model_ = nullptr;
    llama_context*      ctx_   = nullptr;
    const llama_vocab*  vocab_ = nullptr;
};

} // namespace

namespace wb {

void LlamaWorkerLoop(std::string modelPath) {
    static LlamaBrain brain;
    if (!brain.init(modelPath)) {
        LOGE("brain init failed; all actors stay on vanilla AI");
        return;
    }
    for (;;) {
        Snapshot s = SnapshotQueue::get().popWait();     // blocks
        Intent intent = brain.classify(s);

        ActorDecision d{};
        d.intent    = intent;
        d.expiresAt = GameNow() + 6.0;                   // TTL: 6 game seconds
        std::snprintf(d.mood, sizeof(d.mood), "%s", "local");
        DecisionStore::get().set(s.hash, d);
    }
}

} // namespace wb
