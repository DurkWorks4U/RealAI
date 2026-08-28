# WorldBox vanilla AI — reference (reconstructed from the IL2CPP dump)

Read this **before** adding anything. It reconstructs how WorldBox actors think
and move in the *unmodified* game, from the Il2CppDumper `dump.cs` (arm64-v8a).
Nothing here is a mod — it's the map of the territory. Part 2 shows the seams a
mod plugs into; Part 3 is a no-LLM plan to make decisions and movement more
realistic, built on top of what already exists.

> Names like `ddbecdedcedddbddbebcceb` are the game's obfuscated class names.
> Gameplay classes (`Actor`, `BaseSimObject`, the `Beh*` nodes) are un-obfuscated.
> All offsets/RVAs are from one dump — **verify against your build** before use.

---

## Part 1 — How vanilla AI works

### 1.1 Class hierarchy

```
BaseWorldObject (MonoBehaviour)
 └─ BaseMapObject
     └─ BaseSimObject      // stats, kingdom, city, position, health, status effects
         └─ ActorBase       // targets, movement, traits, personality, the `ai` controller
             └─ Actor        // the living creature: the u*/b* update pipeline
```

Key fields (offsets in the object):

| Field | Offset | Type | Meaning |
|---|---|---|---|
| `BaseSimObject._alive` | 0x69 | bool | alive gate |
| `BaseSimObject.object_destroyed` | 0x68 | bool | freed gate |
| `BaseSimObject.stats` | 0x88 | BaseStats | string-keyed stat dict (health max, speed, damage…) |
| `BaseSimObject.kingdom` / `.city` | 0x70 / 0x78 | — | political/social membership |
| `BaseSimObject.base_data` | 0xA8 | BaseObjectData | serialized data incl. `health` @0x58 |
| `BaseSimObject.curTransformPosition` | 0xC0 | Vector3 | world position |
| `BaseSimObject._hashcode` | 0xD8 | int | stable id |
| `ActorBase.beh_actor_target` | 0x100 | BaseSimObject* | the behaviour system's current actor target |
| `ActorBase.beh_tile_target` / `.beh_building_target` | 0xF0 / 0xF8 | — | tile/building targets |
| `ActorBase.attackedBy` | 0x138 | BaseSimObject* | last attacker |
| `ActorBase.attackTarget` / `.has_attack_target` | 0x210 / 0x218 | — | combat target |
| `ActorBase.data` | 0x148 | ActorData | needs/skills (hunger @0xE4, x/y, level, favorite @0x100…) |
| `ActorBase.race` | 0x140 | Race | species rules |
| `ActorBase.s_personality` | 0x288 | personality asset | temperament (carries a BaseStats modifier block) |
| `ActorBase.has_trait_*` | 0x2B9–0x2BE | bool | peaceful, fire_resistant, light, madness, burning… |
| `ActorBase.ai` | 0x2C8 | behaviour controller | **the brain** (see 1.3) |
| `ActorBase.current_path` / `.current_path_index` | 0x1C8 / 0x1C4 | — | active path |
| `ActorBase.citizen_job` | 0x2D0 | job asset | profession/job |
| `ActorBase.unit_group` / `.is_group_leader` | 0xE8 / 0x2C0 | — | squad membership |

### 1.2 The per-frame update pipeline (on `Actor`)

Each actor's `update(float pElapsed)` runs an ordered pipeline of small steps.
Their names in the dump make the order explicit (RVAs from this dump):

| Step | Method | RVA | What it does |
|---|---|---|---|
| u1 | `u1_checkInside` | 0x1B1F124 | inside building/boat handling |
| u2 | `u2_updateChildren` | 0x1B1F22C | sub-components (baby, hover, …) |
| u3 | `u3_spriteAnimation` | 0x1B1F26C | animation |
| u4 | `u4_deadCheck` | 0x1B1F2A4 | death handling |
| u5 | `u5_curTileAction` | 0x1B200E0 | current-tile effects |
| u6 | `u6_checkFrozen` | 0x1B1F2EC | frozen status |
| u7 | `u7_checkTraitEffects` | 0x1B1F350 | trait ticks |
| u8 | `u8_checkItemEffects` | 0x1B1F7A0 | item ticks |
| u9 | `u9_checkUpdateTimers` | 0x1B1F30C | timers |
| u10 | `u10_checkSmoothMovement` | 0x1B1FE3C | interpolated movement |
| b1 | `b1_checkUnderForce` | 0x1B1FBF0 | physics forces (knockback) |
| b2 | `b2_checkCurrentEnemyTarget` | 0x1B1FC3C | validate current enemy |
| b3 | `b3_findEnemyTarget` | 0x1B1FC70 | acquire an enemy |
| b4 | `b4_checkTaskVerifier` | 0x1B1FCB0 | is the current behaviour task still valid? |
| b5 | `b5_checkPathMovement` | 0x1B1FD30 | follow the path |
| **b6** | **`b6_updateAI`** | **0x1B1FDC0** | **tick the behaviour tree (the decision step)** |

Supporting: `updateHunger` (0x1B1C210), `updatePos` (0x1B1DCA0),
`updateAge` (0x1B1DD54), `tryToAttack` (0x1B1D2D4), `makeWait` (0x1B1CE74),
`restoreHealth` (0x1B1C9E4), `getHit` (0x19A0DB0), `getMaxHealth` (0x199A1FC),
`ActorBase.addForce` (0x1997568).

**b6 is the decision seam.** b2/b3 feed it targets, b5 executes its movement,
b4 decides when to switch tasks.

### 1.3 The behaviour-tree system (`namespace ai.behaviours`)

This is the actual "AI." It is a **data-driven behaviour tree**, not hardcoded
`if`/`else`. Three layers:

- **`Actor.ai`** (field @0x2C8, class `ddbecdedcedddbddbebcceb`) — the per-actor
  controller. Generic over `<Actor, …, BehaviourTaskActor, BehaviourActionActor, …>`.
  It holds the actor's current **task** and ticks it every frame from `b6_updateAI`.

- **`BehaviourTaskActor`** — a **task** = an ordered collection of action nodes
  (a small tree/sequence). Fields include `fighting`, `speed_mod`,
  `moveFromBlock`, `swim_to_island`, `ignoreFightCheck`. Tasks are built
  data-side in `BehaviourTaskActorLibrary` (`initTasksMobs()`, etc.).

- **`BehaviourActionActor`** — a **leaf action node**. Each returns a `BehResult`
  (success / fail / running) and carries **preconditions**:
  `null_check_city`, `null_check_kingdom`, `null_check_tile_target`,
  `null_check_building_target`, `null_check_actor_target`,
  `check_building_target_non_usable`. `errorsFound(Actor)` runs those gates;
  `forceTask(Actor, string task, bool clean)` switches the actor to a named task.

There are **119 action nodes** in this build. A representative slice:

```
Needs / animal:   BehAnimalCheckHungry, BehAnimalFindTile, BehBabymakingTime
Combat:           BehAttackActorTarget, BehActive, BehActorAddStatus,
                  BehActorRemoveStatus, BehActorCheckBool, BehActorSetBool/Int/Flip
City / society:   BehCheckBuildCity, BehCheckCitizenJob, BehCheckCityArmyGroup,
                  BehCheckCityDestroyed, BehCheckCityWarriorLimit
Bees (example of  BehBeeCheckHome, BehBeeCheckReturnHome, BehBeePollinate,
a full agent):    BehBeeReturnHome
Utility:          Beh0Empty, BehAngleAnimation, BehCheckCure, BehBurnTumorTiles
```

So vanilla actors already: sense (checks), pick a task, run gated actions, move
along a path, fight, eat, breed, build, and do jobs — all selected by whichever
task the `ai` controller currently holds.

### 1.4 Vanilla decision flow (one frame)

```
Actor.update(dt)
  ├─ u1..u10  housekeeping, animation, smooth movement
  ├─ b1       apply knockback forces
  ├─ b2/b3    validate / acquire enemy target  → beh_actor_target, attackTarget
  ├─ b4       task verifier: is current BehaviourTaskActor still valid?
  ├─ b5       follow current_path toward target/tile
  └─ b6  ────► Actor.ai.tick():
                run current BehaviourTaskActor
                 → for each BehaviourActionActor:
                      errorsFound()? gate on null-checks/preconditions
                      execute() → BehResult (success/fail/running)
                      may call forceTask() to switch tasks, set targets,
                      attack (tryToAttack), wait (makeWait), etc.
```

Needs (hunger via `updateHunger`/`ActorData.hunger`), traits, personality, and
kingdom/city context all feed the node checks that decide which task wins.

---

## Part 2 — The seams a mod plugs into

A native mod (see `../src/`) hooks `b6_updateAI` and can:

1. **Read** any field above through the safety helpers (`Safety.hpp`) — hp,
   hunger, targets, traits, personality, group.
2. **Bias task selection** by calling the game's own `forceTask(actor, "TaskName")`
   to push the actor onto a chosen behaviour task — this cooperates with the tree
   instead of fighting it.
3. **Nudge movement** via `addForce`, or set `beh_tile_target` / `beh_actor_target`
   before `b5` runs.
4. **Act directly** with `tryToAttack`, `makeWait`, `restoreHealth` when you want
   to bypass the tree for one intent.

The golden rule stays: on any uncertain read, call the original `b6_updateAI` and
change nothing — that's what keeps it from crashing (`SIGSEGV`).

---

## Part 3 — Making it more realistic (no LLM), step by step

The vanilla tree is capable but its **task *selection*** is relatively coarse and
deterministic. Four layers, cheap enough to run on every actor every frame, turn
that into varied, context-sensitive, characterful behaviour. Each builds on the
last; do them in order.

### Layer 1 — Utility-based task selection (biggest win)

Instead of accepting the tree's default task, **score** candidate tasks each
frame from weighted considerations and `forceTask` the winner.

```
score(Flee)      = threat · curve(1 - hpFrac)      · timidity
score(Attack)    = threat · curve(hpFrac)          · aggression
score(SeekFood)  = curve(hunger)                   · (inCombat ? 0.2 : 1)
score(Heal)      = curve(1 - hpFrac)               · hasHealMeans
score(Work)      = jobAvailable                    · diligence
score(Socialize) = social · safety                 · sociability
score(Wander)    = 0.1   (baseline)
```

- **Response curves** (`curve(x)=x*x` or a sigmoid) make needs urgent only near
  the extremes — 90% HP doesn't flee, 15% panics.
- Map each winning score to a real vanilla task name and call `forceTask`.

### Layer 2 — Steering / movement (makes it *look* smart)

Sophistication reads mostly through motion. Blend classic steering forces and
feed the result to `addForce`:

```
move = seek(target)·w1 + flee(threat)·w2 + separation(neighbours)·w3
     + alignment(group)·w4 + cohesion(group)·w5 + wander()·w6
```

Separation stops the overlap-clumping; cohesion+alignment make groups travel like
groups; flee makes routs scatter naturally. Clamp and smooth so it doesn't jitter.

### Layer 3 — Needs / drives (gives them daily rhythms)

Maintain slowly-decaying drives per actor (hunger already exists @0xE4; add
fatigue, safety, social as your own map keyed by hashcode). Feed them into the
Layer-1 scores. Actors then cycle eat → work → socialize → rest — temporal
texture is most of what "alive" means.

### Layer 4 — Personality + mood + variety

- Pull weights (`timidity`, `aggression`, `sociability`, `diligence`) from the
  actor's real `s_personality` (0x288) and `has_trait_*` bytes so **two identical
  situations produce different choices** — that's perceived personality.
- Add a small affective state (fear/anger/calm) that decays and **spreads to
  neighbours** (contagion) → emergent panics and rallies.
- Pick with **softmax / weighted-random** over the top scores, not strict argmax,
  so a crowd isn't robotically uniform.

### Optional Layer 5 — depth

- **Perception + memory** blackboard: remember threat/food tile locations, forget
  over time, share within a `unit_group`.
- **Group AI**: leader (`is_group_leader`) sets a squad goal; members hold
  formation and flank. Uses `unit_group` @0xE8.
- **Influence/danger maps**: avoid dangerous tiles, move toward resources.

### How this maps onto the existing module

The module on this branch already has the safety layer, the field bindings, the
`Intent` enum, the `DecisionStore`, and the apply logic in `b6_updateAI`. To go
LLM-free, **replace the llama worker with an inline utility scorer**:

- Delete `LlamaBridge.cpp` and the queue/TTL machinery (a scorer is cheap enough
  to run inline — no thread, no cache).
- Add `Personality.hpp` (reads `s_personality` + trait bytes → weights),
  `Utility.hpp` (scores + response curves + softmax), `Steering.hpp` (forces).
- In `my_b6_updateAI`: compute the winning task, `forceTask` it (or set targets +
  `addForce`), then call the original. Keep every safety gate.

Result: varied, needs-driven, personality-weighted behaviour on **all** actors,
deterministic, zero network, zero model RAM, no thermal cost.

---

## Part 4 — Handoff prompt for a fresh Claude chat

```
I'm modding my own single-player copy of WorldBox (Unity IL2CPP, arm64) with a
native mod under native/customai/. Read native/customai/docs/VANILLA_AI_REFERENCE.md
first — it reconstructs the game's vanilla behaviour-tree AI (the ai.behaviours
system: Actor.ai controller, BehaviourTaskActor tasks, 119 BehaviourActionActor
nodes) and the per-frame u*/b* update pipeline, with the real field offsets and
method RVAs. The decision seam is Actor::b6_updateAI (RVA 0x1B1FDC0).

Goal: make actor decisions and movement more realistic WITHOUT an LLM, by
layering utility-based task selection (score → forceTask), steering-force
movement (→ addForce), needs/drives, and personality/mood weighting on top of the
vanilla tree — running inline for every actor.

Please implement <the layer you want next, e.g. "Layer 1 utility scorer +
Personality.hpp reading s_personality/trait offsets, as a drop-in replacement for
the llama worker">.

Rules: single-player/personal use; no networking/telemetry; read game memory only
through Safety.hpp (never weaken its checks); keep all raw addresses in
GameBindings.hpp; cooperate with the vanilla behaviour tree via forceTask rather
than fighting it; always fall through to the original b6_updateAI on any doubt.
```

---

*Reconstructed from a static dump for personal, single-player modding. Verify all
offsets against your own build. Respect the game's EULA; don't redistribute
binaries.*
