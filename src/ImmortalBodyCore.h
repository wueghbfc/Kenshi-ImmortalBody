#ifndef IMMORTAL_BODY_CORE_H
#define IMMORTAL_BODY_CORE_H

#include <stdint.h>
#include <stdio.h>
#include <math.h>
#include <string.h>

// ---------------------------------------------------------------------------
// Verified Kenshi x64 (v1.0.68) struct layouts (partial / offset-exact)
// ---------------------------------------------------------------------------
struct Damages {
    float cut;          // +0x00
    float blunt;        // +0x04
    float pierce;       // +0x08
    float cutIntoStun;  // +0x0c (extra stun converted from cut/pierce by armor)
    float bleedMult;    // +0x10
    float armorPen;     // +0x14
}; // sizeof == 0x18

static inline float CalcTotalDamage(const Damages* d) {
    if (!d) return 0.0f;
    float total = d->cut + d->blunt + d->pierce + d->cutIntoStun;
    if (!isfinite(total) || total < 0.0f) return 0.0f;
    return total;
}

static inline void ScaleDamages(Damages* d, float factor) {
    if (!d || !isfinite(factor)) return;
    if (factor < 0.0f) factor = 0.0f;
    d->cut         *= factor;
    d->blunt       *= factor;
    d->pierce      *= factor;
    d->cutIntoStun *= factor;
}

static inline void ZeroDamages(Damages* d) {
    if (!d) return;
    d->cut         = 0.0f;
    d->blunt       = 0.0f;
    d->pierce      = 0.0f;
    d->cutIntoStun = 0.0f;
    d->bleedMult   = 0.0f;
}

// Game struct accessor offsets (all verified against kenshi_x64.exe v1.0.68)
enum KenshiOffsets {
    OFF_CHAR_RACEDATA      = 0x2E0, // Character -> RaceData*
    OFF_CHAR_MEDSYS        = 0x458, // Character -> embedded MedicalSystem

    OFF_RACE_GAMEDATA      = 0x40,  // RaceData -> GameData*
    OFF_RACE_HEAL_RATE     = 0x58,  // RaceData -> float healRate
    OFF_RACE_BLEED_RATE    = 0x5C,  // RaceData -> float bleedRate

    OFF_GAMEDATA_NAME      = 0x28,  // GameData -> MSVC std::string name
    OFF_GAMEDATA_STRINGID  = 0x58,  // GameData -> MSVC std::string stringID

    OFF_MED_OWNER          = 0xE0,  // MedicalSystem -> Character*
    OFF_MED_UNCONCIOUS     = 0x161, // MedicalSystem -> uint8_t unconcious
    OFF_MED_DEAD           = 0x164, // MedicalSystem -> uint8_t dead
    OFF_MED_PART_COUNT     = 0x198, // MedicalSystem -> uint32_t partCount
    OFF_MED_PARTS          = 0x1A0, // MedicalSystem -> HealthPartStatus**

    OFF_PART_MEDSYS        = 0x10,  // HealthPartStatus -> MedicalSystem*
    OFF_PART_OWNER         = 0x18,  // HealthPartStatus -> Character*
    OFF_PART_SELF_HEAL     = 0x30,  // HealthPartStatus -> uint8_t selfHealing
    OFF_PART_DEATH         = 0x32,  // HealthPartStatus -> uint8_t vital (Head/Chest/Stomach)
    OFF_PART_FLESH         = 0x40,  // HealthPartStatus -> float flesh
    OFF_PART_STUN          = 0x44,  // HealthPartStatus -> float stun
    OFF_PART_BANDAGED      = 0x48,  // HealthPartStatus -> float bandaged
    OFF_PART_SPLINT        = 0x4C,  // HealthPartStatus -> float splint
    OFF_PART_WEAR          = 0x50,  // HealthPartStatus -> float wear
    OFF_PART_BASE_MAX_HP   = 0x54,  // HealthPartStatus -> float baseMaxHP
    OFF_PART_AGE_SCALE     = 0x58,  // HealthPartStatus -> float ageScale
    OFF_PART_HP_MULT       = 0x5C,  // HealthPartStatus -> float hpMult
    OFF_PART_HEALTH_RATIO  = 0x60,  // HealthPartStatus -> float healthRatio

    OFF_COMBAT_OWNER       = 0x188  // CombatClass -> Character* owner
};

// Lightweight view struct used by core helpers and unit tests
struct PartView {
    uint8_t* raw;
};

static inline float PartGetF32(const uint8_t* p, uint32_t off) {
    return *(const float*)(p + off);
}
static inline void PartSetF32(uint8_t* p, uint32_t off, float v) {
    *(float*)(p + off) = v;
}

static inline float PartEffectiveMaxHP(const uint8_t* part) {
    if (!part) return 0.0f;
    float maxHp = PartGetF32(part, OFF_PART_BASE_MAX_HP)
                * PartGetF32(part, OFF_PART_AGE_SCALE)
                * PartGetF32(part, OFF_PART_HP_MULT)
                - PartGetF32(part, OFF_PART_WEAR);
    if (!isfinite(maxHp) || maxHp <= 0.0f) return 0.0f;
    return maxHp;
}

static inline float PartEffectiveHP(const uint8_t* part) {
    if (!part) return 0.0f;
    float hp = PartGetF32(part, OFF_PART_FLESH)
             - PartGetF32(part, OFF_PART_STUN)
             + PartGetF32(part, OFF_PART_SPLINT);
    return isfinite(hp) ? hp : 0.0f;
}

// Restores flesh toward effectiveMaxHP and reduces stun toward 0.
// Clamps bandaged so flesh + bandaged <= effectiveMaxHP, and updates
// healthRatio = (flesh - stun + splint) / effectiveMaxHP (matches vanilla 0x14064fad6).
static inline float HealPartRaw(uint8_t* part, float amount) {
    if (!part || !isfinite(amount) || amount <= 0.0f) return 0.0f;
    float maxHp = PartEffectiveMaxHP(part);
    if (maxHp <= 0.0f) return 0.0f;

    float flesh    = PartGetF32(part, OFF_PART_FLESH);
    float stun     = PartGetF32(part, OFF_PART_STUN);
    float bandaged = PartGetF32(part, OFF_PART_BANDAGED);
    float splint   = PartGetF32(part, OFF_PART_SPLINT);

    float rem = amount;
    float healed = 0.0f;

    if (flesh < maxHp && rem > 0.0f) {
        float missingFlesh = maxHp - flesh;
        float addFlesh = (rem < missingFlesh) ? rem : missingFlesh;
        flesh += addFlesh;
        rem -= addFlesh;
        healed += addFlesh;
    }

    if (stun > 0.0f && rem > 0.0f) {
        float subStun = (rem < stun) ? rem : stun;
        stun -= subStun;
        rem -= subStun;
        healed += subStun;
    }

    float maxBandage = maxHp - flesh;
    if (maxBandage < 0.0f) maxBandage = 0.0f;
    if (bandaged > maxBandage) bandaged = maxBandage;
    if (bandaged < 0.0f) bandaged = 0.0f;

    PartSetF32(part, OFF_PART_FLESH, flesh);
    PartSetF32(part, OFF_PART_STUN, stun);
    PartSetF32(part, OFF_PART_BANDAGED, bandaged);
    PartSetF32(part, OFF_PART_HEALTH_RATIO, (flesh - stun + splint) / maxHp);
    return healed;
}

static inline void HealAllLimbsRaw(uint8_t* medSys, float amount) {
    if (!medSys || !isfinite(amount) || amount <= 0.0f) return;
    uint32_t count = *(const uint32_t*)(medSys + OFF_MED_PART_COUNT);
    uint8_t** parts = *(uint8_t***)(medSys + OFF_MED_PARTS);
    if (!parts || count == 0 || count > 64) return;
    for (uint32_t i = 0; i < count; ++i) {
        if (parts[i]) {
            HealPartRaw(parts[i], amount);
        }
    }
}

static inline void HealAllLimbsPercentRaw(uint8_t* medSys, float percent) {
    if (!medSys || !isfinite(percent) || percent <= 0.0f) return;
    uint32_t count = *(const uint32_t*)(medSys + OFF_MED_PART_COUNT);
    uint8_t** parts = *(uint8_t***)(medSys + OFF_MED_PARTS);
    if (!parts || count == 0 || count > 64) return;
    for (uint32_t i = 0; i < count; ++i) {
        uint8_t* p = parts[i];
        if (!p) continue;
        float maxHp = PartEffectiveMaxHP(p);
        if (maxHp > 0.0f) {
            HealPartRaw(p, percent * maxHp);
        }
    }
}

static inline int IsAnyVitalBelowFractionRaw(const uint8_t* medSys, float fraction) {
    if (!medSys) return 0;
    uint32_t count = *(const uint32_t*)(medSys + OFF_MED_PART_COUNT);
    uint8_t** parts = *(uint8_t***)(medSys + OFF_MED_PARTS);
    if (!parts || count == 0 || count > 64) return 0;
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t* p = parts[i];
        if (!p) continue;
        if (p[OFF_PART_DEATH] == 0) continue;
        float maxHp = PartEffectiveMaxHP(p);
        if (maxHp <= 0.0f) continue;
        float effHp = PartEffectiveHP(p);
        if (effHp < fraction * maxHp) {
            return 1;
        }
    }
    return 0;
}

static inline int FindPartIndexRaw(const uint8_t* medSys, const uint8_t* targetPart) {
    if (!medSys || !targetPart) return -1;
    uint32_t count = *(const uint32_t*)(medSys + OFF_MED_PART_COUNT);
    uint8_t** parts = *(uint8_t***)(medSys + OFF_MED_PARTS);
    if (!parts || count == 0 || count > 64) return -1;
    for (uint32_t i = 0; i < count; ++i) {
        if (parts[i] == targetPart) return (int)i;
    }
    return -1;
}

// ---------------------------------------------------------------------------
// Configuration
// ---------------------------------------------------------------------------
struct ImmortalConfig {
    int   enabled;
    char  raceStringID[128];
    char  raceName[128];

    // Mechanic 1: Low-HP melee lifesteal
    float lowHpThreshold;        // 0.50f
    float lowHpLifestealRatio;   // 0.50f (full-limb heal per point of dealt damage)

    // Mechanic 2: Ranged immunity
    int   rangedImmunity;        // 1

    // Mechanic 3: 3s per-limb damage cap
    double capWindowSeconds;     // 3.0
    float  capMaxFraction;       // 0.30f

    // Mechanic 4: Sheng / Heng / Chun cycle
    float springHealPerStack;    // 0.05f (5% maxHP/s per stack to all limbs)
    float springDmgPerStack;     // 0.10f (+10% outgoing melee dmg per stack)
    float springHoldSeconds;     // 10.0f (reset on ANY incoming attack, incl. blocked/immune)
    float springDecayDuration;   // 10.0f (linearly decay from decayBase to 0 over 10s)

    // Mechanic 5: 3-cycle empowered strike
    int   cyclesForEmpower;      // 3
    float empoweredDmgMult;      // 2.0f (multiplicative with Spring)
    float empoweredHealRatio;    // 1.00f (full-limb heal per point of dealt damage)

    int   enableHUD;             // 1 (native HealthText bar override)
    int   hudWidthSpaces;        // 38 (total target width in ASCII space units)
    int   enableLogging;         // 1
};

static inline void InitDefaultConfig(ImmortalConfig* cfg) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->enabled             = 1;
    strcpy(cfg->raceStringID, "10-ImmortalBody.mod");
    // UTF-8 for "不灭之躯"
    strcpy(cfg->raceName, "\xE4\xB8\x8D\xE7\x81\xAD\xE4\xB9\x8B\xE8\xBA\xAF");

    cfg->lowHpThreshold      = 0.50f;
    cfg->lowHpLifestealRatio = 0.50f;
    cfg->rangedImmunity      = 1;

    cfg->capWindowSeconds    = 3.0;
    cfg->capMaxFraction      = 0.30f;

    cfg->springHealPerStack  = 0.05f;
    cfg->springDmgPerStack   = 0.10f;
    cfg->springHoldSeconds   = 10.0f;
    cfg->springDecayDuration = 10.0f;

    cfg->cyclesForEmpower    = 3;
    cfg->empoweredDmgMult    = 2.0f;
    cfg->empoweredHealRatio  = 1.00f;

    cfg->enableHUD           = 1;
    cfg->hudWidthSpaces      = 38;
    cfg->enableLogging       = 1;
}

// ---------------------------------------------------------------------------
// Per-Character State Machine & 3s Limb Damage Window
// ---------------------------------------------------------------------------
enum CycleState {
    CYCLE_SHENG = 0, // 生: take capped dmg, reflect 100% D_post (pre-cap) to attacker
    CYCLE_HENG  = 1, // 恒: take 0 dmg (no cap used), heal ALL limbs by 100% D_post
    CYCLE_CHUN  = 2  // 春: take capped dmg, +1 uncapped spring stack, reset 10s hold
};

enum CoreLimits {
    MAX_TRACKED_PARTS  = 16,
    MAX_DMG_EVENTS     = 64
};

struct DmgEvent {
    double time;
    float  amount;
};

struct LimbWindow {
    DmgEvent events[MAX_DMG_EVENTS];
    uint32_t count;
};

struct CharacterState {
    void*      character;
    void*      raceData;
    double     localTime;
    uint32_t   cycleState;          // CycleState
    float      springStacks;        // uncapped
    float      decayBase;           // snapshot of springStacks when refreshed/stacked
    float      timeSinceLastAttack; // counts up in update(); reset to 0 on ANY incoming attack
    int32_t    completedCycles;     // 0..cyclesForEmpower-1
    int32_t    empoweredReady;      // 0 or 1 (max 1 charge, does not stack)
    LimbWindow limbWindows[MAX_TRACKED_PARTS];
};

static inline void InitCharacterState(CharacterState* s, void* ch, void* raceData) {
    memset(s, 0, sizeof(*s));
    s->character  = ch;
    s->raceData   = raceData;
    s->cycleState = CYCLE_SHENG;
}

static inline void RefreshSpringTimer(CharacterState* s) {
    if (!s) return;
    s->timeSinceLastAttack = 0.0f;
    s->decayBase = s->springStacks;
}

static inline float ComputeOutgoingMeleeMult(const CharacterState* s, const ImmortalConfig* cfg, int* outEmpowerActive) {
    if (outEmpowerActive) *outEmpowerActive = 0;
    if (!s || !cfg) return 1.0f;
    float mult = 1.0f + cfg->springDmgPerStack * s->springStacks;
    if (s->empoweredReady) {
        mult *= cfg->empoweredDmgMult;
        if (outEmpowerActive) *outEmpowerActive = 1;
    }
    return mult;
}

// Prunes expired events outside trailing capWindowSeconds and returns total used damage.
static inline float PruneAndSumLimbWindow(LimbWindow* w, double now, double windowSec) {
    if (!w) return 0.0f;
    uint32_t write = 0;
    float sum = 0.0f;
    for (uint32_t i = 0; i < w->count; ++i) {
        if (now - w->events[i].time <= windowSec) {
            w->events[write] = w->events[i];
            sum += w->events[write].amount;
            ++write;
        }
    }
    w->count = write;
    return sum;
}

// Applies trailing-window per-limb damage cap to d.
// Returns the actual damage allowed (after capping). Records event if allowed > 0.
static inline float ApplyLimbCap(CharacterState* s, int partIdx, float effectiveMaxHP,
                                 Damages* d, const ImmortalConfig* cfg) {
    float incoming = CalcTotalDamage(d);
    if (!s || !d || incoming <= 0.0f || effectiveMaxHP <= 0.0f) return incoming;
    if (partIdx < 0 || partIdx >= MAX_TRACKED_PARTS) return incoming;

    LimbWindow* w = &s->limbWindows[partIdx];
    float used = PruneAndSumLimbWindow(w, s->localTime, cfg->capWindowSeconds);
    float maxAllowed = cfg->capMaxFraction * effectiveMaxHP;
    float remaining = maxAllowed - used;
    if (remaining < 0.0f) remaining = 0.0f;

    float applied = incoming;
    if (incoming > remaining) {
        if (remaining <= 0.0f) {
            ZeroDamages(d);
            applied = 0.0f;
        } else {
            ScaleDamages(d, remaining / incoming);
            applied = remaining;
        }
    }

    if (applied > 0.0f) {
        // Coalesce into last slot if within 0.05s so 64 slots can cover >3.0s at any hit rate
        if (w->count > 0 && (s->localTime - w->events[w->count - 1].time) < 0.05) {
            w->events[w->count - 1].amount += applied;
        } else if (w->count < MAX_DMG_EVENTS) {
            w->events[w->count].time   = s->localTime;
            w->events[w->count].amount = applied;
            ++w->count;
        } else {
            // Absolute fallback: fold into last bucket
            w->events[MAX_DMG_EVENTS - 1].time    = s->localTime;
            w->events[MAX_DMG_EVENTS - 1].amount += applied;
        }
    }

    return applied;
}

// Result of handling an unblocked, non-ranged-immune incoming hit in applyDamage.
struct IncomingHitOutcome {
    int   skipOrigApplyDamage; // 1 when damage is zeroed (HENG or exhausted 3s cap)
    int   shouldReflect;       // 1 when SHENG reflects dPost to attacker
    int   healedHeng;          // 1 when HENG healed all limbs by dPost
    int   stackedChun;         // 1 when CHUN added +1 spring stack
    int   gainedEmpower;       // 1 when 3rd cycle completed and empoweredReady turned on
    float dPost;               // post-armor incoming damage before cap/heng
    float appliedDamage;       // actual damage passed to origApplyDamage (0 if skipped)
    Damages reflectDmg;        // exact post-armor pre-cap copy for reflection
    uint32_t executedState;    // state executed for this hit
};

// Executes the current cycle state for an unblocked, non-ranged-immune hit with dPost > 0,
// then advances SHENG -> HENG -> CHUN -> SHENG (+ cycle counter & empower charge).
static inline IncomingHitOutcome ProcessIncomingEffectiveHit(
    CharacterState* victimState,
    uint8_t* victimMedSys,
    int partIdx,
    float effectiveMaxHP,
    Damages* d,
    const ImmortalConfig* cfg)
{
    IncomingHitOutcome out;
    memset(&out, 0, sizeof(out));

    float dPost = CalcTotalDamage(d);
    out.dPost = dPost;
    if (!victimState || !victimMedSys || !d || !cfg || dPost <= 0.0f) {
        out.appliedDamage = dPost;
        return out;
    }

    out.executedState = victimState->cycleState;

    // Any effective incoming hit also refreshes Spring's 10s decay hold.
    RefreshSpringTimer(victimState);

    switch (victimState->cycleState) {
    case CYCLE_SHENG: {
        out.reflectDmg    = *d;
        out.shouldReflect = 1;
        float applied = ApplyLimbCap(victimState, partIdx, effectiveMaxHP, d, cfg);
        out.appliedDamage = applied;
        if (applied <= 0.0f) {
            out.skipOrigApplyDamage = 1;
        }
        victimState->cycleState = CYCLE_HENG;
        break;
    }
    case CYCLE_HENG: {
        ZeroDamages(d);
        out.skipOrigApplyDamage = 1;
        out.appliedDamage       = 0.0f;
        out.healedHeng          = 1;
        HealAllLimbsRaw(victimMedSys, dPost);
        victimState->cycleState = CYCLE_CHUN;
        break;
    }
    case CYCLE_CHUN: {
        float applied = ApplyLimbCap(victimState, partIdx, effectiveMaxHP, d, cfg);
        out.appliedDamage = applied;
        if (applied <= 0.0f) {
            out.skipOrigApplyDamage = 1;
        }
        victimState->springStacks += 1.0f; // NO stack cap
        victimState->decayBase     = victimState->springStacks;
        victimState->timeSinceLastAttack = 0.0f;
        out.stackedChun = 1;

        victimState->cycleState = CYCLE_SHENG;
        victimState->completedCycles += 1;
        if (victimState->completedCycles >= cfg->cyclesForEmpower) {
            victimState->empoweredReady  = 1; // max 1 charge, does not stack
            victimState->completedCycles = 0;
            out.gainedEmpower = 1;
        }
        break;
    }
    default:
        victimState->cycleState = CYCLE_SHENG;
        out.appliedDamage = ApplyLimbCap(victimState, partIdx, effectiveMaxHP, d, cfg);
        if (out.appliedDamage <= 0.0f) out.skipOrigApplyDamage = 1;
        break;
    }

    return out;
}

// Advances local time, heals all limbs from Spring stacks while alive, and linearly decays
// Spring stacks after springHoldSeconds without any incoming attack.
static inline void UpdateImmortalState(CharacterState* s, uint8_t* medSys, float dt, const ImmortalConfig* cfg) {
    if (!s || !medSys || !cfg) return;
    if (!isfinite(dt) || dt <= 0.0f) return;
    if (dt > 1.0f) dt = 1.0f;

    s->localTime += (double)dt;

    if (medSys[OFF_MED_DEAD] != 0) return;

    if (s->springStacks > 0.0f) {
        // 1. Heal ALL limbs by dt * springHealPerStack * springStacks * effectiveMaxHP
        float healPct = dt * cfg->springHealPerStack * s->springStacks;
        HealAllLimbsPercentRaw(medSys, healPct);

        // 2. Hold timer + linear decay after springHoldSeconds
        s->timeSinceLastAttack += dt;
        if (s->timeSinceLastAttack >= cfg->springHoldSeconds) {
            float decayDt = s->timeSinceLastAttack - cfg->springHoldSeconds;
            if (decayDt > dt) decayDt = dt;

            float decayRate = (cfg->springDecayDuration > 0.0f)
                            ? (s->decayBase / cfg->springDecayDuration)
                            : s->decayBase;
            s->springStacks -= decayDt * decayRate;
            if (s->springStacks <= 1e-5f) {
                s->springStacks = 0.0f;
                s->decayBase    = 0.0f;
            }
        }
    } else {
        s->timeSinceLastAttack += dt;
    }
}

// Computes total full-limb heal applied to attacker after an unblocked melee hit lands.
// Checks low-HP threshold BEFORE applying heals so empowered (100%) + low-HP (50%) stack to 150%.
static inline float ProcessOutgoingMeleeLanded(
    CharacterState* attackerState,
    uint8_t* attackerMedSys,
    int empoweredActive,
    float postArmorDmg,
    float actualAppliedDmg,
    const ImmortalConfig* cfg)
{
    if (!attackerState || !attackerMedSys || !cfg) return 0.0f;
    if (postArmorDmg <= 0.0f) return 0.0f;

    int isLowHp = IsAnyVitalBelowFractionRaw(attackerMedSys, cfg->lowHpThreshold);
    float healRatio = 0.0f;

    if (empoweredActive) {
        attackerState->empoweredReady = 0;
        healRatio += cfg->empoweredHealRatio;
    }
    if (isLowHp) {
        healRatio += cfg->lowHpLifestealRatio;
    }

    float healAmount = (actualAppliedDmg > 0.0f && healRatio > 0.0f)
                     ? (healRatio * actualAppliedDmg)
                     : 0.0f;
    if (healAmount > 0.0f) {
        HealAllLimbsRaw(attackerMedSys, healAmount);
    }
    return healAmount;
}

// ---------------------------------------------------------------------------
// Native HealthText HUD Formatting Helpers (Kenshi DatapanelGUI::setHealthText)
// ---------------------------------------------------------------------------
static inline int ClampHudWidthSpaces(int widthSpaces) {
    if (widthSpaces < 16) return 16;
    if (widthSpaces > 60) return 60;
    return widthSpaces;
}

static inline int IsMyGuiHexDigit(char c) {
    return (c >= '0' && c <= '9') ||
           (c >= 'a' && c <= 'f') ||
           (c >= 'A' && c <= 'F');
}

static inline int StartsWithMyGuiColor(const char* s) {
    if (!s || s[0] != '#') return 0;
    for (int i = 1; i <= 6; ++i) {
        if (!IsMyGuiHexDigit(s[i])) return 0;
    }
    return 1;
}

// Estimates rendered visual width in tenths of an ASCII space (calibrated to Kenshi's
// HealthText box: inner width ~221px, 1 ASCII space ~5.57px = 10 units).
// Skips MyGUI #RRGGBB color tags (0 width).
static inline int MeasureMyGuiTextUnits(const char* s) {
    if (!s) return 0;
    int units = 0;
    for (size_t i = 0; s[i] != '\0'; ) {
        if (s[i] == '#') {
            if (StartsWithMyGuiColor(s + i)) {
                i += 7;
                continue;
            }
            if (s[i + 1] == '#') {
                units += 16;
                i += 2;
                continue;
            }
        }
        unsigned char c = (unsigned char)s[i];
        if (c >= 0x80) {
            size_t adv = ((c & 0xE0) == 0xC0) ? 2 : ((c & 0xF0) == 0xE0) ? 3 : 4;
            for (size_t k = 0; k < adv && s[i] != '\0'; ++k) ++i;
            units += 25;
            continue;
        }
        if (c == ' ') {
            units += 10;
        } else if (c >= '0' && c <= '9') {
            units += 18;
        } else if (c == '.' || c == ',' || c == ':' || c == ';' ||
                   c == '!' || c == '|' || c == 'i' || c == 'l' ||
                   c == 'I' || c == '\'') {
            units += 9;
        } else {
            units += 16;
        }
        ++i;
    }
    return units;
}

static inline const char* GetCycleStateColoredTag(uint32_t cycleState) {
    switch (cycleState) {
    case CYCLE_HENG:
        return "#0A3D8F\xE6\x81\x92"; // #0A3D8F恒 (deep blue ink on parchment)
    case CYCLE_CHUN:
        return "#14661E\xE6\x98\xA5"; // #14661E春 (deep green ink on parchment)
    case CYCLE_SHENG:
    default:
        return "#991100\xE7\x94\x9F"; // #991100生 (deep crimson ink on parchment)
    }
}

static inline const char* GetCycleStateNameUtf8(uint32_t cycleState) {
    switch (cycleState) {
    case CYCLE_HENG:  return "\xE6\x81\x92"; // 恒
    case CYCLE_CHUN:  return "\xE6\x98\xA5"; // 春
    case CYCLE_SHENG:
    default:          return "\xE7\x94\x9F"; // 生
    }
}

static inline void FillSpaces(char* dst, int count) {
    if (count < 0) count = 0;
    if (count > 64) count = 64;
    for (int i = 0; i < count; ++i) dst[i] = ' ';
    dst[count] = '\0';
}

// Formats Kenshi's native centered HealthText bar as a pinned 3-column layout:
//   Left edge : 生 / 恒 / 春 (+ ★ immediately beside it when 3-cycle empower is ready)
//   Center    : Original vanilla status caption (e.g. "正常", KO, etc., preserving color)
//   Right edge: Spring stack count (%.1f), expanding inward as digits grow (2-/3-digit).
static inline void FormatHealthTextCaption(
    const CharacterState* s,
    const char* origCaption,
    int hudWidthSpaces,
    char* outBuf,
    size_t outSize)
{
    if (!outBuf || outSize == 0) return;

    uint32_t state = s ? s->cycleState : CYCLE_SHENG;
    float stacks = (s && isfinite(s->springStacks) && s->springStacks > 0.0f) ? s->springStacks : 0.0f;
    int empower = (s && s->empoweredReady) ? 1 : 0;
    const char* stateTag = GetCycleStateColoredTag(state);

    char stackStr[32];
    snprintf(stackStr, sizeof(stackStr), "%.1f", stacks);
    int rightUnits = MeasureMyGuiTextUnits(stackStr);

    char leftBuf[48];
    int leftUnits;
    if (empower) {
        // ★ = UTF-8 \xE2\x98\x85
        snprintf(leftBuf, sizeof(leftBuf), "%s#8A4B00\xE2\x98\x85", stateTag);
        leftUnits = 50;
    } else {
        snprintf(leftBuf, sizeof(leftBuf), "%s", stateTag);
        leftUnits = 25;
    }

    int targetUnits = ClampHudWidthSpaces(hudWidthSpaces) * 10;
    int halfTarget  = targetUnits / 2;

    if (origCaption && origCaption[0]) {
        int midUnits      = MeasureMyGuiTextUnits(origCaption);
        int totalGapUnits = targetUnits - leftUnits - midUnits - rightUnits;
        int totalSpaces   = (totalGapUnits >= 20) ? ((totalGapUnits + 5) / 10) : 2;
        int leftGapUnits  = halfTarget - leftUnits - (midUnits / 2);
        int leftSpaces    = (leftGapUnits >= 10) ? ((leftGapUnits + 5) / 10) : 1;
        int rightSpaces   = totalSpaces - leftSpaces;
        if (rightSpaces < 1) {
            rightSpaces = 1;
            leftSpaces  = (totalSpaces > 1) ? (totalSpaces - 1) : 1;
        }
        if (leftSpaces > 60) leftSpaces = 60;
        if (rightSpaces > 60) rightSpaces = 60;

        char ls[68], rs[68];
        FillSpaces(ls, leftSpaces);
        FillSpaces(rs, rightSpaces);

        const char* midColorPrefix = StartsWithMyGuiColor(origCaption) ? "" : "#1A120B";
        snprintf(outBuf, outSize, "%s%s%s%s%s#1A120B%s",
                 leftBuf, ls, midColorPrefix, origCaption, rs, stackStr);
    } else {
        int totalGapUnits = targetUnits - leftUnits - rightUnits;
        int gap = (totalGapUnits >= 20) ? ((totalGapUnits + 5) / 10) : 2;
        if (gap > 60) gap = 60;

        char sp[68];
        FillSpaces(sp, gap);
        snprintf(outBuf, outSize, "%s%s#1A120B%s", leftBuf, sp, stackStr);
    }
}

// Preserves original tooltip (if any) and appends detailed 不灭之躯 status.
static inline void FormatHealthTextTooltip(
    const CharacterState* s,
    const ImmortalConfig* cfg,
    const char* origTooltip,
    char* outBuf,
    size_t outSize)
{
    if (!outBuf || outSize == 0) return;
    outBuf[0] = '\0';

    uint32_t state = s ? s->cycleState : CYCLE_SHENG;
    float stacks = (s && isfinite(s->springStacks) && s->springStacks > 0.0f) ? s->springStacks : 0.0f;
    float timeSince = (s && isfinite(s->timeSinceLastAttack) && s->timeSinceLastAttack > 0.0f)
                    ? s->timeSinceLastAttack : 0.0f;
    int completed = s ? s->completedCycles : 0;
    int empower = (s && s->empoweredReady) ? 1 : 0;

    float healPerSecPct = cfg ? (cfg->springHealPerStack * stacks * 100.0f) : (5.0f * stacks);
    float dmgBonusPct   = cfg ? (cfg->springDmgPerStack * stacks * 100.0f) : (10.0f * stacks);
    float holdSec       = cfg ? cfg->springHoldSeconds : 10.0f;
    int cyclesReq       = cfg ? cfg->cyclesForEmpower : 3;
    float empMult       = cfg ? cfg->empoweredDmgMult : 2.0f;

    char body[512];
    int pos = 0;

    pos += snprintf(body + pos, sizeof(body) - (size_t)pos,
        "\xE3\x80\x90\xE4\xB8\x8D\xE7\x81\xAD\xE4\xB9\x8B\xE8\xBA\xAF\xE3\x80\x91" // 【不灭之躯】
        "\xE5\xA2\x83\xE7\x95\x8C\xEF\xBC\x9A%s" // 境界：%s
        " (\xE7\x94\x9F\xE5\x8F\x8D\xE4\xBC\xA4/\xE6\x81\x92\xE5\x8C\x96\xE7\x96\x97/\xE6\x98\xA5\xE5\x8F\xA0\xE5\xB1\x82)\n", // (生反伤/恒化疗/春叠层)
        GetCycleStateNameUtf8(state));

    if (pos > 0 && (size_t)pos < sizeof(body)) {
        pos += snprintf(body + pos, sizeof(body) - (size_t)pos,
            "\xE6\x98\xA5\xE5\xB1\x82\xE6\x95\xB0\xEF\xBC\x9A%.1f \xE5\xB1\x82" // 春层数：%.1f 层
            "\xEF\xBC\x88+%.1f%%/\xE7\xA7\x92\xE5\x9B\x9E\xE8\xA1\x80\xEF\xBC\x8C+%.0f%%\xE8\xBF\x91\xE6\x88\x98\xE4\xBC\xA4\xE5\xAE\xB3\xEF\xBC\x89\n", // （+%.1f%%/秒回血，+%.0f%%近战伤害）
            stacks, healPerSecPct, dmgBonusPct);
    }

    if (stacks > 0.0f && pos > 0 && (size_t)pos < sizeof(body)) {
        float holdRem = holdSec - timeSince;
        if (holdRem > 0.0f) {
            pos += snprintf(body + pos, sizeof(body) - (size_t)pos,
                "\xE7\xBB\xB4\xE6\x8C\x81\xE5\x89\xA9\xE4\xBD\x99\xEF\xBC\x9A%.1f \xE7\xA7\x92\n", // 维持剩余：%.1f 秒
                holdRem);
        } else {
            pos += snprintf(body + pos, sizeof(body) - (size_t)pos,
                "\xE7\x8A\xB6\xE6\x80\x81\xEF\xBC\x9A\xE8\xA1\xB0\xE5\x87\x8F\xE4\xB8\xAD\n"); // 状态：衰减中
        }
    }

    if (pos > 0 && (size_t)pos < sizeof(body)) {
        if (empower) {
            snprintf(body + pos, sizeof(body) - (size_t)pos,
                "\xE2\x98\x85 3\xE8\xBD\xAE\xE7\x88\x86\xE5\x8F\x91\xE5\xB0\xB1\xE7\xBB\xAA" // ★ 3轮爆发就绪
                "\xEF\xBC\x88\xE4\xB8\x8B\xE6\xAC\xA1\xE8\xBF\x91\xE6\x88\x98\xC3\x97%.1f\xE4\xBC\xA4\xE5\xAE\xB3+\xE5\x85\xA8\xE8\x82\xA2\xE5\x9B\x9E\xE8\xA1\x80\xEF\xBC\x89", // （下次近战×%.1f伤害+全肢回血）
                empMult);
        } else {
            snprintf(body + pos, sizeof(body) - (size_t)pos,
                "\xE8\xBD\xAE\xE8\xBD\xAC\xEF\xBC\x9A%d/%d", // 轮转：%d/%d
                completed, cyclesReq);
        }
    }

    if (origTooltip && origTooltip[0]) {
        snprintf(outBuf, outSize, "%s\n\n%s", origTooltip, body);
    } else {
        snprintf(outBuf, outSize, "%s", body);
    }
}

#endif // IMMORTAL_BODY_CORE_H
