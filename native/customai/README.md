# CustomAI — on-device LLM behaviour for WorldBox (IL2CPP native mod)

A static native mod for the **single-player** sandbox game WorldBox. It hooks the
per-actor AI step in `libil2cpp.so` and lets a small **on-device** language model
(via `llama.cpp`) choose each "favorite" character's high-level intent, which the
native code then executes every frame through the game's own behaviour verbs.

No MelonLoader / LemonLoader / BepInEx. No cloud, no API key, no network — the
model runs locally on the phone.

> **Scope & intent.** This is for modifying your own copy of a single-player game
> for personal play. Don't redistribute the game's copyrighted binaries or a
> repacked APK. Keep it to your device.

---

## How it works (the one idea that matters)

An LLM is far too slow to run per-actor per-frame (WorldBox ticks hundreds of
actors at ~60 FPS). So the model is a **slow strategy oracle** behind a fast
native loop:

```
                (60 FPS, every actor, non-blocking)
 b6_updateAI ──► gate (alive? favorite?) ──► apply CACHED intent via game verbs
      │                                              ▲
      │ push snapshot if intent stale (TTL)          │ writes intent
      ▼                                              │
 SnapshotQueue ──► LlamaWorkerLoop ──► llama.cpp (1 actor at a time)
                   (one thread, one llama_context)   │
                                       GBNF grammar ─┘  (output ∈ 7 intents only)
```

- **Grammar-constrained output** (GBNF) means even a 1–3B model can *only* emit
  one of `WANDER ATTACK FLEE SEEK_FOOD SOCIALIZE GUARD HEAL` — it is physically
  incapable of producing an unparseable answer.
- **TTL cache** (6 game-seconds): between refreshes the native loop keeps
  executing the last intent, so the model is consulted rarely.
- **Selection budget**: only actors flagged `favorite` get an LLM brain; the rest
  keep vanilla AI. Bounds CPU, heat, and battery.
- **Fail-safe**: every uncertain path falls through to the original AI. A slow,
  missing, or wrong model just means that actor plays vanilla — never a crash.

The intent → action mapping uses methods that exist in the game binary
(`tryToAttack`, `makeWait`, `addForce`, `restoreHealth`).

---

## Layout

```
native/customai/
├── CMakeLists.txt          NDK build (Dobby + KittyMemory + llama.cpp)
├── build.sh                one-shot arm64 build
├── src/
│   ├── GameBindings.hpp    ⇐ ALL version-specific RVAs/offsets (edit after updates)
│   ├── Safety.hpp          addrReadable / safeRead / safeWrite (anti-SIGSEGV)
│   ├── AIDecision.hpp       Intent vocab, DecisionStore, SnapshotQueue
│   ├── CustomAI.cpp         the hook + apply logic + install (fast side)
│   └── LlamaBridge.cpp      llama.cpp worker + GBNF classifier (slow side)
└── third_party/
    └── fetch.sh            clones Dobby, KittyMemory, llama.cpp
```

---

## Build

```bash
cd native/customai
./third_party/fetch.sh                       # clone Dobby, KittyMemory, llama.cpp
export ANDROID_NDK=~/Android/Sdk/ndk/26.3.11579264
./build.sh                                    # → build/libCustomAI.so (arm64-v8a)
```

WorldBox ships **arm64-v8a** IL2CPP; this builds that ABI only.

---

## Get a model (GGUF)

Pick a small **instruct** model, Q4_K_M. Default recommendation: Qwen2.5-1.5B.

```bash
# via huggingface-cli (pip install huggingface_hub)
huggingface-cli download Qwen/Qwen2.5-1.5B-Instruct-GGUF \
  qwen2.5-1.5b-instruct-q4_k_m.gguf --local-dir .
```

Alternatives: `bartowski/Llama-3.2-1B-Instruct-GGUF` (lightest, ~0.8 GB RAM),
`bartowski/Llama-3.2-3B-Instruct-GGUF` (smartest, ~2 GB RAM — high-RAM phones only).

---

## Deploy

1. **Push the model** to the app's files dir and update `kModelPath` in
   `src/CustomAI.cpp` to match your package name:
   ```bash
   adb push qwen2.5-1.5b-instruct-q4_k_m.gguf \
     /sdcard/Android/data/com.your.worldbox/files/wb_ai_model.gguf
   ```

2. **Decompile the APK**
   ```bash
   apktool d WorldBox.apk -o wb_src
   cp build/libCustomAI.so wb_src/lib/arm64-v8a/
   ```

3. **Make the app load it.** In the launch activity's smali (Unity apps use a
   `UnityPlayerActivity` subclass named in `AndroidManifest.xml`), add to
   `onCreate` right after `.locals`:
   ```smali
   const-string v0, "CustomAI"
   invoke-static {v0}, Ljava/lang/System;->loadLibrary(Ljava/lang/String;)V
   ```
   Your `__attribute__((constructor))` fires the moment the linker maps the lib;
   the init thread then waits for `libil2cpp.so` before hooking.

4. **Rebuild + re-sign** (Android rejects unsigned/mismatched APKs)
   ```bash
   apktool b wb_src -o WorldBox_mod.apk
   apksigner sign --ks my.keystore --out WorldBox_signed.apk WorldBox_mod.apk
   adb install -r WorldBox_signed.apk
   ```

5. **Watch it work**
   ```bash
   adb logcat -s CustomAI LlamaBridge
   ```
   Mark a unit as *favorite* in-game; it starts getting model-chosen intents.

---

## After a WorldBox update: re-derive the numbers

Addresses change every version. To fix:

1. Re-dump the new `libil2cpp.so` + `global-metadata.dat` with **Il2CppDumper**.
2. In the new `dump.cs`, find `b6_updateAI`, `tryToAttack`, `makeWait`,
   `addForce`, `restoreHealth` and copy their `RVA:` values into
   `src/GameBindings.hpp`.
3. Confirm the field offsets (`_alive`, `base_data`, `data`, `health`,
   `favorite`, `curTransformPosition`) still read the same.
4. Rebuild. Nothing else references a raw address.

For update resilience without a re-dump, swap the fixed RVA for a KittyMemory
byte-pattern scan of the function prologue.

---

## Tuning knobs

| Where | Knob | Effect |
|---|---|---|
| `LlamaBridge.cpp` | `n_threads` | CPU cores used per inference |
| `LlamaBridge.cpp` | `n_ctx` | context size (keep small; prompts are tiny) |
| `LlamaWorkerLoop` | `expiresAt + 6.0` | decision TTL (higher = fewer inferences) |
| `CustomAI.cpp` | `ActorIsLLMControlled` | which actors get a brain (default: favorites) |
| `GameBindings.hpp` | grammar / intents | extend the action vocabulary |

---

## Caveats (read before shipping)

- **RAM**: a 1.5B Q4 model is ~1 GB *on top of* WorldBox. On 4 GB phones prefer
  the 1B model; watch for OOM kills. `use_mmap=true` avoids a double copy.
- **First inference** is slow (load + warm-up); it happens once at startup.
- **Thermals/battery**: the TTL cache + favorites-only budget are what keep this
  from pinning cores. Don't remove the throttle.
- **llama.cpp API drift**: symbol names in `LlamaBridge.cpp` match a recent
  (2025) checkout. If yours differs, cross-check
  `llama.cpp/examples/simple/simple.cpp` at your pinned commit.
- The RVAs/offsets shipped in `GameBindings.hpp` came from one specific dump.
  **Verify against your build.**

---

## Instructions for a fresh Claude chat (paste this)

If you want Claude to continue this in a new session, paste the block below. It
carries the context, the goal, and the guardrails so a cold session picks up
correctly.

```
I'm modifying my own copy of the single-player game WorldBox for personal play.
It's a Unity IL2CPP (arm64-v8a) Android game. I have a native mod skeleton at
native/customai/ in this repo that hooks Actor::b6_updateAI in libil2cpp.so and
drives "favorite" actors' behaviour with an on-device llama.cpp model
(GBNF-constrained to 7 intents), applied through the game's own verbs.

Architecture: a fast Dobby hook reads/writes game memory only through the
Safety.hpp helpers (null/alignment/mapping checks), applies a cached intent each
frame, and pushes throttled snapshots to a single worker thread that runs
llama.cpp and writes decisions back into a TTL cache. Every uncertain path falls
through to the original AI so it can never SIGSEGV.

All version-specific addresses live in src/GameBindings.hpp and were derived from
an Il2CppDumper dump.cs.

Please help me with: <your task — e.g. "add a SEEK_FOOD action that calls the
game's food-finding method", "wire ActorIsLLMControlled to near-camera actors
instead of favorites", "add a byte-pattern scanner so RVAs survive game updates",
or "write the llama_chat_apply_template version of buildPrompt for Qwen2.5">.

Rules: keep it single-player/personal-use; don't add networking or telemetry;
never weaken the Safety.hpp checks; keep all raw addresses in GameBindings.hpp;
match the existing file style.
```

---

*Educational / personal-use game modding. Respect the game's EULA and don't
redistribute copyrighted binaries.*
