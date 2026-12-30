// Verification harness for ImmortalBody.dll & ImmortalBodyCore.h
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <assert.h>

#include "ImmortalBodyCore.h"

struct MockChar {
    uint8_t medSys[0x200];
    uint8_t parts[7][0x80];
    uint8_t* partPtrs[7];

    void init(float maxHp = 150.0f) {
        memset(this, 0, sizeof(*this));
        for (int i = 0; i < 7; ++i) {
            partPtrs[i] = parts[i];
            // 0=Head, 1=Chest, 2=Stomach (vital), 3..6=arms/legs
            parts[i][OFF_PART_DEATH] = (i < 3) ? 1 : 0;
            parts[i][OFF_PART_SELF_HEAL] = 1;
            PartSetF32(parts[i], OFF_PART_FLESH, maxHp);
            PartSetF32(parts[i], OFF_PART_STUN, 0.0f);
            PartSetF32(parts[i], OFF_PART_BANDAGED, 0.0f);
            PartSetF32(parts[i], OFF_PART_SPLINT, 0.0f);
            PartSetF32(parts[i], OFF_PART_WEAR, 0.0f);
            PartSetF32(parts[i], OFF_PART_BASE_MAX_HP, maxHp);
            PartSetF32(parts[i], OFF_PART_AGE_SCALE, 1.0f);
            PartSetF32(parts[i], OFF_PART_HP_MULT, 1.0f);
            PartSetF32(parts[i], OFF_PART_HEALTH_RATIO, 1.0f);
        }
        *(uint32_t*)(medSys + OFF_MED_PART_COUNT) = 7;
        *(uint8_t***)(medSys + OFF_MED_PARTS) = partPtrs;
    }

    float eff(int i) const { return PartEffectiveHP(parts[i]); }
    float maxEff(int i) const { return PartEffectiveMaxHP(parts[i]); }
    float ratio(int i) const { return PartGetF32(parts[i], OFF_PART_HEALTH_RATIO); }
    void setFlesh(int i, float v) { PartSetF32(parts[i], OFF_PART_FLESH, v); }
    void setStun(int i, float v) { PartSetF32(parts[i], OFF_PART_STUN, v); }
    void setBandage(int i, float v) { PartSetF32(parts[i], OFF_PART_BANDAGED, v); }
    void setWear(int i, float v) { PartSetF32(parts[i], OFF_PART_WEAR, v); }
};

static int approx(float a, float b, float eps = 1e-3f) {
    return fabsf(a - b) <= eps;
}

static Damages makeDmg(float cut, float blunt = 0.0f, float pierce = 0.0f, float stun = 0.0f, float bleed = 1.0f) {
    Damages d;
    d.cut = cut; d.blunt = blunt; d.pierce = pierce; d.cutIntoStun = stun;
    d.bleedMult = bleed; d.armorPen = 0.0f;
    return d;
}

int main(void) {
    // 1. DLL LoadLibrary + GetProcAddress on all 3 exports
    HMODULE h = LoadLibraryA("..\\ImmortalBody.dll");
    if (!h) {
        printf("[FAIL] LoadLibraryA failed (err=%lu)\n", GetLastError());
        return 1;
    }
    FARPROC pStartOgre = GetProcAddress(h, "dllStartPlugin");
    FARPROC pStopOgre  = GetProcAddress(h, "dllStopPlugin");
    FARPROC pStartREK  = GetProcAddress(h, "?startPlugin@@YAXXZ");
    printf("dllStartPlugin       = %p\n", (void*)pStartOgre);
    printf("dllStopPlugin        = %p\n", (void*)pStopOgre);
    printf("?startPlugin@@YAXXZ  = %p\n", (void*)pStartREK);
    assert(pStartOgre && pStopOgre && pStartREK);
    FreeLibrary(h);
    printf("[OK] Test 1: All 3 exports resolved cleanly.\n");

    ImmortalConfig cfg;
    InitDefaultConfig(&cfg);

    // 2. Healing helper: flesh, stun, mixed, bandaged clamp, wear, healthRatio
    {
        MockChar c;
        c.init(150.0f);
        c.setWear(0, 10.0f);          // effectiveMaxHP = 140
        c.setFlesh(0, 90.0f);         // missing flesh = 50
        c.setStun(0, 30.0f);          // effectiveHP = 60
        c.setBandage(0, 40.0f);       // flesh+bandage=130 <= 140
        float hAmt = HealPartRaw(c.parts[0], 65.0f); // +50 flesh (->140), -15 stun (->15)
        assert(approx(hAmt, 65.0f));
        assert(approx(PartGetF32(c.parts[0], OFF_PART_FLESH), 140.0f));
        assert(approx(PartGetF32(c.parts[0], OFF_PART_STUN), 15.0f));
        assert(approx(PartGetF32(c.parts[0], OFF_PART_BANDAGED), 0.0f)); // clamped <= 140-140
        assert(approx(c.ratio(0), (140.0f - 15.0f) / 140.0f));
        printf("[OK] Test 2: HealPartRaw flesh/stun/bandage/wear/healthRatio.\n");
    }

    // 3. Mechanic 1: Low-HP melee lifesteal (vital < 50% -> 50% full-limb heal)
    {
        MockChar c;
        c.init(150.0f);
        CharacterState st;
        InitCharacterState(&st, &c, (void*)0x1111);

        // Non-vital limb (arm=3) < 50%, all vitals at 100% -> NO lifesteal
        c.setFlesh(3, 50.0f);
        assert(!IsAnyVitalBelowFractionRaw(c.medSys, 0.50f));
        float h0 = ProcessOutgoingMeleeLanded(&st, c.medSys, 0, 40.0f, 40.0f, &cfg);
        assert(approx(h0, 0.0f) && approx(c.eff(3), 50.0f));

        // Vital limb (Chest=1) at 75.0 (exactly 50%) -> NO lifesteal (< 0.50 strict)
        c.setFlesh(1, 75.0f);
        float hExact = ProcessOutgoingMeleeLanded(&st, c.medSys, 0, 40.0f, 40.0f, &cfg);
        assert(approx(hExact, 0.0f));

        // Vital limb (Stomach=2) at 74.0 (< 50%) -> +50% of 40 = +20 to ALL 7 limbs!
        c.setFlesh(0, 100.0f);
        c.setFlesh(2, 74.0f);
        c.setFlesh(6, 80.0f);
        float hLow = ProcessOutgoingMeleeLanded(&st, c.medSys, 0, 40.0f, 40.0f, &cfg);
        assert(approx(hLow, 20.0f));
        assert(approx(c.eff(0), 120.0f));
        assert(approx(c.eff(1), 95.0f));
        assert(approx(c.eff(2), 94.0f));
        assert(approx(c.eff(3), 70.0f));
        assert(approx(c.eff(6), 100.0f));
        printf("[OK] Test 3: Low-HP melee lifesteal (vital threshold & full-limb heal).\n");
    }

    // 4. Mechanic 3: 3-second per-limb 30% damage cap + proportional scaling + expiry + high hit rate
    {
        MockChar c;
        c.init(150.0f); // 30% cap = 45.0 per limb
        CharacterState st;
        InitCharacterState(&st, &c, (void*)0x2222);

        // Hit 1: 30 total (20 cut, 10 blunt) -> allowed 30
        Damages d1 = makeDmg(20.0f, 10.0f);
        float a1 = ApplyLimbCap(&st, 0, 150.0f, &d1, &cfg);
        assert(approx(a1, 30.0f) && approx(d1.cut, 20.0f) && approx(d1.blunt, 10.0f));

        // Hit 2 (t=1.0s): 30 total (10 cut, 10 blunt, 5 pierce, 5 stun) -> capped to 15 (scale 0.5)
        st.localTime = 1.0;
        Damages d2 = makeDmg(10.0f, 10.0f, 5.0f, 5.0f);
        float a2 = ApplyLimbCap(&st, 0, 150.0f, &d2, &cfg);
        assert(approx(a2, 15.0f));
        assert(approx(d2.cut, 5.0f) && approx(d2.blunt, 5.0f) && approx(d2.pierce, 2.5f) && approx(d2.cutIntoStun, 2.5f));

        // Hit 3 (t=2.0s): limb 0 exhausted -> 0
        st.localTime = 2.0;
        Damages d3 = makeDmg(25.0f);
        float a3 = ApplyLimbCap(&st, 0, 150.0f, &d3, &cfg);
        assert(approx(a3, 0.0f) && approx(CalcTotalDamage(&d3), 0.0f));

        // Limb 1 is independent -> full 45 allowed!
        Damages dL1 = makeDmg(45.0f);
        assert(approx(ApplyLimbCap(&st, 1, 150.0f, &dL1, &cfg), 45.0f));

        // At t=3.1s: Hit 1 (t=0.0) expired, Hit 2 (t=1.0, 15.0) remains -> 30.0 remaining
        st.localTime = 3.1;
        Damages d4 = makeDmg(40.0f);
        assert(approx(ApplyLimbCap(&st, 0, 150.0f, &d4, &cfg), 30.0f));

        // High hit-rate coalescing test: 200 tiny hits across 1.0s -> still capped at 45.0
        CharacterState st2;
        InitCharacterState(&st2, &c, (void*)0x2223);
        float sum = 0.0f;
        for (int i = 0; i < 200; ++i) {
            st2.localTime = i * 0.005;
            Damages di = makeDmg(1.0f);
            sum += ApplyLimbCap(&st2, 2, 150.0f, &di, &cfg);
        }
        assert(approx(sum, 45.0f));
        printf("[OK] Test 4: 3s per-limb 30%% damage cap, scaling, expiry, and coalescing.\n");
    }

    // 5. Mechanic 4: Sheng / Heng / Chun cycle, pre-cap reflect, Heng zero-dmg & no cap, Chun uncapped stacks + 10s hold + 10s linear decay
    {
        MockChar v;
        v.init(150.0f);
        for (int i = 0; i < 7; ++i) v.setFlesh(i, 100.0f); // damaged so Heng heal is observable

        CharacterState st;
        InitCharacterState(&st, &v, (void*)0x3333);
        assert(st.cycleState == CYCLE_SHENG);

        // Hit 1 (SHENG): 60 dmg (pre-cap!). Reflect = 60.0 (pre-cap!), victim capped to 45.0!
        Damages h1 = makeDmg(60.0f);
        IncomingHitOutcome o1 = ProcessIncomingEffectiveHit(&st, v.medSys, 0, 150.0f, &h1, &cfg);
        assert(o1.executedState == CYCLE_SHENG);
        assert(o1.shouldReflect == 1 && approx(CalcTotalDamage(&o1.reflectDmg), 60.0f));
        assert(approx(o1.appliedDamage, 45.0f) && !o1.skipOrigApplyDamage);
        assert(st.cycleState == CYCLE_HENG);

        // Hit 2 (HENG): 20 dmg on limb 0 (cap already exhausted at 45/45!) ->
        // Must STILL zero dmg, skip origApplyDamage, NOT consume cap, and heal ALL 7 limbs by +20!
        Damages h2 = makeDmg(20.0f);
        IncomingHitOutcome o2 = ProcessIncomingEffectiveHit(&st, v.medSys, 0, 150.0f, &h2, &cfg);
        assert(o2.executedState == CYCLE_HENG);
        assert(o2.skipOrigApplyDamage == 1 && approx(o2.appliedDamage, 0.0f) && o2.healedHeng == 1);
        for (int i = 0; i < 7; ++i) assert(approx(v.eff(i), 120.0f));
        assert(st.cycleState == CYCLE_CHUN);

        // Hit 3 (CHUN): 10 dmg -> springStacks = 1.0, cycle -> SHENG, completedCycles = 1
        Damages h3 = makeDmg(10.0f);
        IncomingHitOutcome o3 = ProcessIncomingEffectiveHit(&st, v.medSys, 1, 150.0f, &h3, &cfg);
        assert(o3.executedState == CYCLE_CHUN && o3.stackedChun == 1);
        assert(approx(st.springStacks, 1.0f) && approx(st.decayBase, 1.0f));
        assert(st.cycleState == CYCLE_SHENG && st.completedCycles == 1 && st.empoweredReady == 0);

        // Verify uncapped Spring stacking (complete 10 more cycles -> 11 total stacks!)
        for (int i = 0; i < 30; ++i) {
            st.localTime += 4.0;
            Damages hi = makeDmg(5.0f);
            ProcessIncomingEffectiveHit(&st, v.medSys, 1, 150.0f, &hi, &cfg);
        }
        assert(approx(st.springStacks, 11.0f)); // uncapped!
        assert(st.empoweredReady == 1);         // max 1 charge, does not stack!

        // Test Spring regen, 10s hold, mid-decay refresh (blocked/immune), and 10s linear decay
        v.setFlesh(0, 50.0f);
        st.springStacks = 4.0f;
        st.decayBase = 4.0f;
        st.timeSinceLastAttack = 0.0f;

        // 1s tick: heals 1 * 0.05 * 4 * 150 = 30.0 HP to all limbs, stacks still 4.0
        UpdateImmortalState(&st, v.medSys, 1.0f, &cfg);
        assert(approx(v.eff(0), 80.0f));
        assert(approx(st.springStacks, 4.0f));

        // Advance to exactly 10.0s without attack -> stacks STILL 4.0
        for (int i = 0; i < 9; ++i) UpdateImmortalState(&st, v.medSys, 1.0f, &cfg);
        assert(approx(st.timeSinceLastAttack, 10.0f));
        assert(approx(st.springStacks, 4.0f));

        // Advance 5.0s into decay (t=15.0s) -> linearly at 50% = 2.0 stacks
        for (int i = 0; i < 5; ++i) UpdateImmortalState(&st, v.medSys, 1.0f, &cfg);
        assert(approx(st.springStacks, 2.0f));

        // Blocked melee / immune ranged hit refreshes Spring timer!
        RefreshSpringTimer(&st);
        assert(approx(st.timeSinceLastAttack, 0.0f) && approx(st.decayBase, 2.0f));

        // Hold for another 10.0s -> STILL 2.0 stacks!
        for (int i = 0; i < 10; ++i) UpdateImmortalState(&st, v.medSys, 1.0f, &cfg);
        assert(approx(st.springStacks, 2.0f));

        // Decay for 5.0s -> 1.0 stack; decay for 5.0s more -> 0.0 stacks!
        for (int i = 0; i < 5; ++i) UpdateImmortalState(&st, v.medSys, 1.0f, &cfg);
        assert(approx(st.springStacks, 1.0f));
        for (int i = 0; i < 5; ++i) UpdateImmortalState(&st, v.medSys, 1.0f, &cfg);
        assert(approx(st.springStacks, 0.0f) && approx(st.decayBase, 0.0f));

        // Dead character must NOT heal or decay
        st.springStacks = 5.0f; st.decayBase = 5.0f; st.timeSinceLastAttack = 15.0f;
        v.setFlesh(0, 10.0f);
        v.medSys[OFF_MED_DEAD] = 1;
        UpdateImmortalState(&st, v.medSys, 1.0f, &cfg);
        assert(approx(v.eff(0), 10.0f) && approx(st.springStacks, 5.0f));
        printf("[OK] Test 5: Sheng/Heng/Chun cycle, pre-cap reflect, uncapped Spring, 10s hold/refresh/decay.\n");
    }

    // 6. Mechanic 5: Exact 9-hit 3-cycle charge, x2 multiplicative dmg, blocked keeps charge, 150% stacked heal
    {
        MockChar a;
        a.init(150.0f);
        CharacterState st;
        InitCharacterState(&st, &a, (void*)0x4444);

        // 8 effective hits -> NOT yet empowered
        for (int i = 0; i < 8; ++i) {
            st.localTime += 4.0;
            Damages d = makeDmg(5.0f);
            ProcessIncomingEffectiveHit(&st, a.medSys, 0, 150.0f, &d, &cfg);
            assert(st.empoweredReady == 0);
        }
        // 9th effective hit -> empoweredReady = 1! (and springStacks = 3.0)
        st.localTime += 4.0;
        Damages d9 = makeDmg(5.0f);
        IncomingHitOutcome o9 = ProcessIncomingEffectiveHit(&st, a.medSys, 0, 150.0f, &d9, &cfg);
        assert(o9.gainedEmpower == 1 && st.empoweredReady == 1 && approx(st.springStacks, 3.0f));

        // Outgoing multiplier = (1.0 + 0.10 * 3) * 2.0 = 2.60x
        int empActive = 0;
        float mult = ComputeOutgoingMeleeMult(&st, &cfg, &empActive);
        assert(empActive == 1 && approx(mult, 2.60f));

        // Simulated BLOCKED attack (do not call ProcessOutgoingMeleeLanded) -> charge preserved!
        assert(st.empoweredReady == 1);

        // Simulated UNBLOCKED attack while vital Head=0 is at 70/150 (< 50%), D=40.0
        // Even though empowered 100% heal (+40) would push Head to 110 (>=75), low-HP 50% (+20) MUST stack -> +60 (150%)!
        a.setFlesh(0, 70.0f);
        a.setFlesh(1, 50.0f);
        a.setFlesh(5, 60.0f);
        float healed = ProcessOutgoingMeleeLanded(&st, a.medSys, empActive, 40.0f, 40.0f, &cfg);
        assert(approx(healed, 60.0f)); // 150% of 40.0!
        assert(approx(a.eff(0), 130.0f));
        assert(approx(a.eff(1), 110.0f));
        assert(approx(a.eff(5), 120.0f));
        assert(st.empoweredReady == 0);

        // Subsequent unblocked hit has NO empower -> only Spring 1.30x
        float mult2 = ComputeOutgoingMeleeMult(&st, &cfg, &empActive);
        assert(empActive == 0 && approx(mult2, 1.30f));
        printf("[OK] Test 6: 9-hit empower charge, x2 multiplicative dmg, block keeps charge, 150%% stacked heal.\n");
    }

    // 7. Native HealthText HUD formatting (3-column pinned layout: left state+★, center orig, right inward-growing %.1f)
    {
        auto countSpacesBetween = [](const char* s, const char* leftMarker, const char* rightMarker) -> int {
            const char* p = strstr(s, leftMarker);
            assert(p != NULL);
            p += strlen(leftMarker);
            const char* q = strstr(p, rightMarker);
            assert(q != NULL);
            int n = 0;
            for (const char* cur = p; cur < q; ++cur) {
                assert(*cur == ' ');
                ++n;
            }
            return n;
        };

        char cap[256];
        char tip[768];
        const char* normalUtf8 = "\xE6\xAD\xA3\xE5\xB8\xB8"; // 正常
        const char* dyingUtf8  = "\xE6\xBF\x92\xE6\xAD\xBB"; // 濒死

        // Null state defaults to 生 on left, #1A120B正常 in center, #1A120B0.0 on right (14 / 12 spaces at width 38)
        FormatHealthTextCaption(NULL, normalUtf8, 38, cap, sizeof(cap));
        assert(strstr(cap, "#991100\xE7\x94\x9F") == cap);
        assert(countSpacesBetween(cap, "#991100\xE7\x94\x9F", "#1A120B\xE6\xAD\xA3\xE5\xB8\xB8") == 14);
        assert(countSpacesBetween(cap, "#1A120B\xE6\xAD\xA3\xE5\xB8\xB8", "#1A120B0.0") == 12);
        assert(strstr(cap, "\xE2\x98\x85") == NULL);

        // Stack growth: 4.0 -> 12.5 -> 123.4 keeps leftSpaces fixed (14) and shrinks ONLY rightSpaces (12 -> 10 -> 8)
        CharacterState st;
        InitCharacterState(&st, (void*)0x5555, (void*)0x6666);
        st.cycleState = CYCLE_CHUN;
        st.springStacks = 4.0f;
        FormatHealthTextCaption(&st, normalUtf8, 38, cap, sizeof(cap));
        assert(countSpacesBetween(cap, "#14661E\xE6\x98\xA5", "#1A120B\xE6\xAD\xA3\xE5\xB8\xB8") == 14);
        assert(countSpacesBetween(cap, "#1A120B\xE6\xAD\xA3\xE5\xB8\xB8", "#1A120B4.0") == 12);

        st.cycleState = CYCLE_HENG;
        st.springStacks = 12.5f;
        st.timeSinceLastAttack = 3.5f;
        st.completedCycles = 2;
        FormatHealthTextCaption(&st, normalUtf8, 38, cap, sizeof(cap));
        assert(strstr(cap, "#0A3D8F\xE6\x81\x92") == cap);
        assert(countSpacesBetween(cap, "#0A3D8F\xE6\x81\x92", "#1A120B\xE6\xAD\xA3\xE5\xB8\xB8") == 14);
        assert(countSpacesBetween(cap, "#1A120B\xE6\xAD\xA3\xE5\xB8\xB8", "#1A120B12.5") == 10);

        st.springStacks = 123.4f;
        FormatHealthTextCaption(&st, normalUtf8, 38, cap, sizeof(cap));
        assert(countSpacesBetween(cap, "#0A3D8F\xE6\x81\x92", "#1A120B\xE6\xAD\xA3\xE5\xB8\xB8") == 14);
        assert(countSpacesBetween(cap, "#1A120B\xE6\xAD\xA3\xE5\xB8\xB8", "#1A120B123.4") == 8);

        // Empowered ready=1 appends #8A4B00★ beside 春, shrinks ONLY leftSpaces (14 -> 12), keeps rightSpaces=10
        st.cycleState = CYCLE_CHUN;
        st.springStacks = 12.5f;
        st.empoweredReady = 1;
        FormatHealthTextCaption(&st, normalUtf8, 38, cap, sizeof(cap));
        assert(strstr(cap, "#14661E\xE6\x98\xA5#8A4B00\xE2\x98\x85") == cap);
        assert(countSpacesBetween(cap, "#8A4B00\xE2\x98\x85", "#1A120B\xE6\xAD\xA3\xE5\xB8\xB8") == 12);
        assert(countSpacesBetween(cap, "#1A120B\xE6\xAD\xA3\xE5\xB8\xB8", "#1A120B12.5") == 10);

        // Vanilla colored status (#FF0000濒死) preserves its own color (no #1A120B prepended) and 0-width tag
        char coloredDying[64];
        snprintf(coloredDying, sizeof(coloredDying), "#FF0000%s", dyingUtf8);
        st.empoweredReady = 0;
        st.springStacks = 4.0f;
        FormatHealthTextCaption(&st, coloredDying, 38, cap, sizeof(cap));
        assert(strstr(cap, "#1A120B#FF0000") == NULL);
        assert(countSpacesBetween(cap, "#14661E\xE6\x98\xA5", coloredDying) == 14);
        assert(countSpacesBetween(cap, coloredDying, "#1A120B4.0") == 12);

        // Empty origCaption falls back cleanly without crashing
        FormatHealthTextCaption(&st, "", 38, cap, sizeof(cap));
        assert(strstr(cap, "#14661E\xE6\x98\xA5") == cap);
        assert(strstr(cap, "#1A120B4.0") != NULL);

        // Tooltip preserves origTooltip and appends state/stacks/regen/dmg/empower
        st.springStacks = 12.5f;
        st.empoweredReady = 1;
        FormatHealthTextTooltip(&st, &cfg, "Recovery rate: 10x", tip, sizeof(tip));
        assert(strstr(tip, "Recovery rate: 10x") != NULL);
        assert(strstr(tip, "12.5") != NULL);
        assert(strstr(tip, "+62.5%/") != NULL);
        assert(strstr(tip, "+125%") != NULL);
        assert(strstr(tip, "\xE2\x98\x85") != NULL);
        assert(strstr(tip, "6.5") != NULL); // hold remaining = 10.0 - 3.5

        // Decaying tooltip & non-empowered cycle progress
        st.empoweredReady = 0;
        st.timeSinceLastAttack = 12.0f;
        FormatHealthTextTooltip(&st, &cfg, "", tip, sizeof(tip));
        assert(strstr(tip, "\xE8\xA1\xB0\xE5\x87\x8F\xE4\xB8\xAD") != NULL); // 衰减中
        assert(strstr(tip, "2/3") != NULL);
        printf("[OK] Test 7: Native HealthText 3-column pinned HUD & tooltip formatting.\n");
    }

    printf("\n[ALL PASSED] ImmortalBody verification completed cleanly.\n");
    return 0;
}
