// ImmortalBody - Dual-mode Kenshi x64 plugin (Standalone Ogre3D + RE_Kenshi)
// Implements 5 race-specific passive mechanics for 不灭之躯 (10-ImmortalBody.mod):
//   1. Low-HP melee lifesteal (vital < 50% -> heal ALL limbs by 50% dealt dmg)
//   2. Ranged immunity (hitByHarpoon / hitType==6 / harpoon!=null)
//   3. 3-second per-limb 30% max HP damage cap
//   4. 生 (SHENG) / 恒 (HENG) / 春 (CHUN) three-state cycle (+ uncapped Spring stacks,
//      10s hold refreshed on ANY incoming attack incl. blocked/immune, 10s linear decay)
//   5. 3-cycle (9 effective hits) empowered strike (x2 multiplicative with Spring,
//      100% full-limb heal stacking additively with lifesteal -> 150%; kept on block)
//
// Zero C++ runtime dependencies: pure Win32 + C runtime headers only.
// Never modifies kenshi_x64.exe on disk; patches only in memory via unique AOB scans.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "ImmortalBodyCore.h"

// ---------------------------------------------------------------------------
// Globals & Lifecycle State
// ---------------------------------------------------------------------------
static HMODULE          g_hModule      = NULL;
static volatile LONG    g_initState    = 0; // 0=uninit, 1=init, 2=ready, 3=stopped
static CRITICAL_SECTION g_logLock;
static int              g_logLockReady = 0;
static FILE*            g_logFile      = NULL;
static volatile LONG    g_logCount     = 0;
static ImmortalConfig   g_cfg;

// ---------------------------------------------------------------------------
// Character State Table (heap-allocated entries, O(1) open-addressing hash)
// ---------------------------------------------------------------------------
enum { STATE_TABLE_CAP = 512 }; // power of 2
static CharacterState*  g_stateSlots[STATE_TABLE_CAP];
static void*            g_stateTombstone = (void*)(uintptr_t)1;
static CRITICAL_SECTION g_stateLock;
static int              g_stateLockReady = 0;

static inline uint32_t HashPtr(const void* p) {
    uintptr_t x = (uintptr_t)p;
    x ^= x >> 16;
    x *= 0x45d9f3bU;
    x ^= x >> 16;
    return (uint32_t)x;
}

static CharacterState* FindStateLocked(void* ch) {
    if (!ch) return NULL;
    uint32_t mask = STATE_TABLE_CAP - 1;
    uint32_t idx = HashPtr(ch) & mask;
    for (uint32_t i = 0; i < STATE_TABLE_CAP; ++i) {
        CharacterState* s = g_stateSlots[(idx + i) & mask];
        if (!s) return NULL;
        if (s == (CharacterState*)g_stateTombstone) continue;
        if (s->character == ch) return s;
    }
    return NULL;
}

static void RemoveStateLocked(void* ch) {
    if (!ch) return;
    uint32_t mask = STATE_TABLE_CAP - 1;
    uint32_t idx = HashPtr(ch) & mask;
    for (uint32_t i = 0; i < STATE_TABLE_CAP; ++i) {
        uint32_t slot = (idx + i) & mask;
        CharacterState* s = g_stateSlots[slot];
        if (!s) return;
        if (s == (CharacterState*)g_stateTombstone) continue;
        if (s->character == ch) {
            HeapFree(GetProcessHeap(), 0, s);
            g_stateSlots[slot] = (CharacterState*)g_stateTombstone;
            return;
        }
    }
}

static CharacterState* GetOrCreateStateLocked(void* ch, void* raceData) {
    if (!ch) return NULL;
    CharacterState* existing = FindStateLocked(ch);
    if (existing) {
        if (existing->raceData != raceData) {
            // Pointer reused for a different character/race: reset state cleanly
            InitCharacterState(existing, ch, raceData);
        }
        return existing;
    }

    uint32_t mask = STATE_TABLE_CAP - 1;
    uint32_t idx = HashPtr(ch) & mask;
    int firstTomb = -1;
    for (uint32_t i = 0; i < STATE_TABLE_CAP; ++i) {
        uint32_t slot = (idx + i) & mask;
        CharacterState* s = g_stateSlots[slot];
        if (!s) {
            uint32_t target = (firstTomb >= 0) ? (uint32_t)firstTomb : slot;
            CharacterState* ns = (CharacterState*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(CharacterState));
            if (!ns) return NULL;
            InitCharacterState(ns, ch, raceData);
            g_stateSlots[target] = ns;
            return ns;
        }
        if (s == (CharacterState*)g_stateTombstone && firstTomb < 0) {
            firstTomb = (int)slot;
        }
    }
    return NULL;
}

static void ClearAllStates(void) {
    if (!g_stateLockReady) return;
    EnterCriticalSection(&g_stateLock);
    for (uint32_t i = 0; i < STATE_TABLE_CAP; ++i) {
        CharacterState* s = g_stateSlots[i];
        if (s && s != (CharacterState*)g_stateTombstone) {
            HeapFree(GetProcessHeap(), 0, s);
        }
        g_stateSlots[i] = NULL;
    }
    LeaveCriticalSection(&g_stateLock);
}

// MSVC x64 std::string ABI view (read-only borrow for const std::string& callees)
struct MsvcStdString {
    union {
        char buf[16];
        const char* ptr;
    } u;
    uint64_t size;
    uint64_t cap;
};

static inline void MakeMsvcStringView(MsvcStdString* out, const char* cstr) {
    memset(out, 0, sizeof(*out));
    if (!cstr) {
        out->cap = 15;
        return;
    }
    size_t len = strlen(cstr);
    if (len < 16) {
        memcpy(out->u.buf, cstr, len + 1);
        out->size = (uint64_t)len;
        out->cap  = 15;
    } else {
        out->u.ptr = cstr;
        out->size  = (uint64_t)len;
        out->cap   = (uint64_t)(len | 15);
    }
}

static inline const char* GetMsvcStringCStr(const MsvcStdString* s) {
    if (!s || s->size == 0) return "";
    if (s->size > 4096 || s->cap < s->size || s->cap > 65536) return "";
    const char* ptr = (s->cap >= 16) ? s->u.ptr : s->u.buf;
    return ptr ? ptr : "";
}

// ---------------------------------------------------------------------------
// Function Pointer Typedefs (verified against kenshi_x64.exe v1.0.68)
// ---------------------------------------------------------------------------
typedef int      (__fastcall *CharHitByFn)(void* victim, int hitType, Damages* dmg, void* attacker, void* weapon, int arg6);
typedef uint8_t  (__fastcall *CharHitByHarpoonFn)(void* victim, void* shooter, void* harpoon, uint8_t flag);
typedef void*    (__fastcall *MedApplyHitFn)(void* medSys, uint8_t flag, int hitType, Damages* dmg, int* outPart, void* attacker, int* outArmor, void* harpoon);
typedef void     (__fastcall *MedApplyDamageFn)(void* medSys, void* part, Damages* dmg, uint8_t flag1, uint8_t flag2, const float* dir);
typedef void     (__fastcall *MedUpdateFn)(void* medSys, float dt);
typedef void     (__fastcall *MedGetGUIDataFn)(void* medSys, void* panel, void* a3, void* a4);
typedef void     (__fastcall *DatapanelSetHealthTextFn)(void* panel, const MsvcStdString* caption, const MsvcStdString* tooltip);
typedef void     (__fastcall *CombatAddIncomingAttackerFn)(void* combatClass, void* attackerHand);

static CharHitByFn                 g_origHitBy               = NULL;
static CharHitByHarpoonFn          g_origHitByHarpoon        = NULL;
static MedApplyHitFn               g_origApplyHit            = NULL;
static MedApplyDamageFn            g_origApplyDamage         = NULL;
static MedUpdateFn                 g_origMedUpdate           = NULL;
static MedGetGUIDataFn             g_origMedGetGUIData       = NULL;
static DatapanelSetHealthTextFn    g_origSetHealthText       = NULL;
static CombatAddIncomingAttackerFn g_origAddIncomingAttacker = NULL;

// ---------------------------------------------------------------------------
// Thread-Local Call Context & Re-entrancy Guard
// ---------------------------------------------------------------------------
struct AttackContext {
    void*    victim;
    void*    attacker;
    int      isMelee;
    int      isRangedImmune;
    int      empoweredActive;
    int      applyHitCalled;
    float    postArmorDmg;
    float    actualAppliedDmg;
    int      hitPartIdx;
    AttackContext* prev;
};

static __thread int            g_inReflect   = 0;
static __thread AttackContext* g_attackCtx   = NULL;
static __thread void*          g_guiMedSys   = NULL;

// ---------------------------------------------------------------------------
// Hook Records & Verified AOB Signatures (kenshi_x64.exe v1.0.68)
// ---------------------------------------------------------------------------
struct HookEntry {
    const char*    name;
    const uint8_t* aob;
    size_t         aobLen;
    size_t         stealLen;
    const void*    detour;
    uint8_t*       target;
    uint8_t*       trampoline;
    uint8_t        origBytes[24];
    int            installed;
};

// Character::hitBy @ 0x1404394f0 (18-byte position-independent prologue)
static const uint8_t kAobHitBy[32] = {
    0x40, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41,
    0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8D, 0x6C,
    0x24, 0xF8, 0x48, 0x81, 0xEC, 0x08, 0x01, 0x00,
    0x00, 0x48, 0xC7, 0x45, 0x90, 0xFE, 0xFF, 0xFF
};

// Character::hitByHarpoon @ 0x140439c90 (20-byte position-independent prologue)
static const uint8_t kAobHitByHarpoon[32] = {
    0x48, 0x8B, 0xC4, 0x56, 0x57, 0x41, 0x54, 0x48,
    0x83, 0xEC, 0x70, 0x48, 0xC7, 0x44, 0x24, 0x40,
    0xFE, 0xFF, 0xFF, 0xFF, 0x48, 0x89, 0x58, 0x08,
    0x48, 0x89, 0x68, 0x10, 0x0F, 0x29, 0x70, 0xD8
};

// MedicalSystem::applyHit @ 0x1406508d0 (14-byte position-independent prologue)
static const uint8_t kAobApplyHit[32] = {
    0x48, 0x8B, 0xC4, 0x55, 0x56, 0x57, 0x41, 0x54,
    0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8D,
    0xA8, 0xF8, 0xFC, 0xFF, 0xFF, 0x48, 0x81, 0xEC,
    0xD0, 0x03, 0x00, 0x00, 0x48, 0xC7, 0x45, 0x50
};

// MedicalSystem::applyDamage @ 0x14064f300 (15-byte position-independent prologue)
static const uint8_t kAobApplyDamage[32] = {
    0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C,
    0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x57,
    0x48, 0x83, 0xEC, 0x30, 0xF3, 0x41, 0x0F, 0x10,
    0x08, 0xF3, 0x0F, 0x10, 0x41, 0x70, 0x48, 0x8B
};

// MedicalSystem::update @ 0x140652000 (17-byte position-independent prologue)
static const uint8_t kAobMedUpdate[32] = {
    0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x20, 0x55,
    0x56, 0x57, 0x48, 0x81, 0xEC, 0xD0, 0x00, 0x00,
    0x00, 0x0F, 0x29, 0x70, 0xD8, 0x0F, 0x29, 0x78,
    0xC8, 0x44, 0x0F, 0x29, 0x40, 0xB8, 0xF3, 0x44
};

// MedicalSystem::getGUIData @ 0x14088a8f0 (14-byte position-independent prologue)
static const uint8_t kAobMedGetGUIData[22] = {
    0x48, 0x8B, 0xC4, 0x55, 0x56, 0x57, 0x41, 0x54,
    0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8D,
    0xA8, 0xC8, 0xF8, 0xFF, 0xFF, 0x48
};

// DatapanelGUI::setHealthText @ 0x140721960 (18-byte position-independent prologue)
static const uint8_t kAobSetHealthText[32] = {
    0x40, 0x57, 0x48, 0x81, 0xEC, 0x80, 0x00, 0x00,
    0x00, 0x48, 0xC7, 0x44, 0x24, 0x20, 0xFE, 0xFF,
    0xFF, 0xFF, 0x48, 0x89, 0x9C, 0x24, 0xA8, 0x00,
    0x00, 0x00, 0x48, 0x8B, 0x05, 0x47, 0x5A, 0x9F
};

// CombatClass::addIncomingAttacker @ 0x14060bcf0 (15-byte position-independent prologue)
static const uint8_t kAobAddIncomingAttacker[48] = {
    0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C,
    0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x57,
    0x41, 0x54, 0x41, 0x55, 0x48, 0x83, 0xEC, 0x20,
    0x8B, 0x7A, 0x08, 0x8B, 0x72, 0x0C, 0x8B, 0x6A,
    0x10, 0x44, 0x8B, 0x62, 0x14, 0x44, 0x8B, 0x6A,
    0x18, 0x48, 0x8D, 0x99, 0x50, 0x02, 0x00, 0x00
};

// ---------------------------------------------------------------------------
// Path & Logging Helpers
// ---------------------------------------------------------------------------
static void GetDirOfModule(HMODULE mod, char* outBuf, size_t outCap) {
    char path[MAX_PATH] = {0};
    DWORD len = GetModuleFileNameA(mod, path, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        outBuf[0] = '\0';
        return;
    }
    char* lastSlash = strrchr(path, '\\');
    char* lastFwd   = strrchr(path, '/');
    if (lastFwd > lastSlash) lastSlash = lastFwd;
    if (lastSlash) *lastSlash = '\0';
    strncpy(outBuf, path, outCap - 1);
    outBuf[outCap - 1] = '\0';
}

static void OpenLogFile(const char* exeDir) {
    if (!g_cfg.enableLogging) return;
    char logPath[MAX_PATH * 2];
    if (exeDir[0]) snprintf(logPath, sizeof(logPath), "%s\\ImmortalBody.log", exeDir);
    else snprintf(logPath, sizeof(logPath), "ImmortalBody.log");
    g_logFile = fopen(logPath, "w");
}

static void LogMsg(const char* fmt, ...) {
    if (!g_cfg.enableLogging || !g_logFile) return;
    if (g_logLockReady) EnterCriticalSection(&g_logLock);
    SYSTEMTIME st;
    GetLocalTime(&st);
    fprintf(g_logFile, "[%02d:%02d:%02d.%03d] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_logFile, fmt, ap);
    va_end(ap);
    fprintf(g_logFile, "\n");
    fflush(g_logFile);
    if (g_logLockReady) LeaveCriticalSection(&g_logLock);
}

static void LogCombat(const char* fmt, ...) {
    if (!g_cfg.enableLogging || !g_logFile) return;
    if (InterlockedIncrement(&g_logCount) > 200) return;
    if (g_logLockReady) EnterCriticalSection(&g_logLock);
    SYSTEMTIME st;
    GetLocalTime(&st);
    fprintf(g_logFile, "[%02d:%02d:%02d.%03d] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_logFile, fmt, ap);
    va_end(ap);
    fprintf(g_logFile, "\n");
    fflush(g_logFile);
    if (g_logLockReady) LeaveCriticalSection(&g_logLock);
}

// ---------------------------------------------------------------------------
// INI Loader
// ---------------------------------------------------------------------------
static int FileExistsA(const char* path) {
    DWORD attr = GetFileAttributesA(path);
    return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) == 0);
}

static float ReadIniFloat(const char* iniPath, const char* key, float defVal, float minVal, float maxVal) {
    char defBuf[64], buf[64];
    snprintf(defBuf, sizeof(defBuf), "%.6f", defVal);
    GetPrivateProfileStringA("ImmortalBody", key, defBuf, buf, (DWORD)sizeof(buf), iniPath);
    char* endPtr = NULL;
    float v = strtof(buf, &endPtr);
    if (endPtr == buf || !isfinite(v)) return defVal;
    if (v < minVal) v = minVal;
    if (v > maxVal) v = maxVal;
    return v;
}

static int ReadIniInt(const char* iniPath, const char* key, int defVal) {
    return (int)GetPrivateProfileIntA("ImmortalBody", key, defVal, iniPath);
}

static void LoadConfig(char* outIniPath, size_t outCap) {
    InitDefaultConfig(&g_cfg);

    char dllDir[MAX_PATH] = {0};
    char exeDir[MAX_PATH] = {0};
    GetDirOfModule(g_hModule, dllDir, sizeof(dllDir));
    GetDirOfModule(NULL, exeDir, sizeof(exeDir));

    char cand[3][MAX_PATH * 2];
    snprintf(cand[0], sizeof(cand[0]), "%s\\ImmortalBody.ini", dllDir);
    snprintf(cand[1], sizeof(cand[1]), "%s\\ImmortalBody.ini", exeDir);
    snprintf(cand[2], sizeof(cand[2]), "%s\\mods\\ImmortalBody\\ImmortalBody.ini", exeDir);

    const char* chosen = NULL;
    for (int i = 0; i < 3; ++i) {
        if (cand[i][0] && FileExistsA(cand[i])) {
            chosen = cand[i];
            break;
        }
    }

    if (!chosen) {
        strncpy(outIniPath, "(defaults - no INI found)", outCap - 1);
        outIniPath[outCap - 1] = '\0';
        return;
    }

    strncpy(outIniPath, chosen, outCap - 1);
    outIniPath[outCap - 1] = '\0';

    g_cfg.enabled = ReadIniInt(chosen, "Enabled", 1) ? 1 : 0;

    char tmp[128] = {0};
    GetPrivateProfileStringA("ImmortalBody", "RaceStringID", g_cfg.raceStringID, tmp, (DWORD)sizeof(tmp), chosen);
    if (tmp[0]) {
        strncpy(g_cfg.raceStringID, tmp, sizeof(g_cfg.raceStringID) - 1);
        g_cfg.raceStringID[sizeof(g_cfg.raceStringID) - 1] = '\0';
    }
    tmp[0] = '\0';
    GetPrivateProfileStringA("ImmortalBody", "RaceName", g_cfg.raceName, tmp, (DWORD)sizeof(tmp), chosen);
    if (tmp[0]) {
        strncpy(g_cfg.raceName, tmp, sizeof(g_cfg.raceName) - 1);
        g_cfg.raceName[sizeof(g_cfg.raceName) - 1] = '\0';
    }

    g_cfg.lowHpThreshold      = ReadIniFloat(chosen, "LowHpThreshold",      0.50f, 0.0f, 1.0f);
    g_cfg.lowHpLifestealRatio = ReadIniFloat(chosen, "LowHpLifestealRatio", 0.50f, 0.0f, 10.0f);
    g_cfg.rangedImmunity      = ReadIniInt(chosen,   "RangedImmunity",      1) ? 1 : 0;
    g_cfg.capWindowSeconds    = (double)ReadIniFloat(chosen, "CapWindowSeconds", 3.0f, 0.1f, 60.0f);
    g_cfg.capMaxFraction      = ReadIniFloat(chosen, "CapMaxFraction",      0.30f, 0.01f, 10.0f);
    g_cfg.springHealPerStack  = ReadIniFloat(chosen, "SpringHealPerStack",  0.05f, 0.0f, 5.0f);
    g_cfg.springDmgPerStack   = ReadIniFloat(chosen, "SpringDmgPerStack",   0.10f, 0.0f, 5.0f);
    g_cfg.springHoldSeconds   = ReadIniFloat(chosen, "SpringHoldSeconds",   10.0f, 0.0f, 300.0f);
    g_cfg.springDecayDuration = ReadIniFloat(chosen, "SpringDecayDuration", 10.0f, 0.1f, 300.0f);
    g_cfg.cyclesForEmpower    = ReadIniInt(chosen,   "CyclesForEmpower",    3);
    if (g_cfg.cyclesForEmpower < 1) g_cfg.cyclesForEmpower = 1;
    g_cfg.empoweredDmgMult    = ReadIniFloat(chosen, "EmpoweredDmgMult",    2.0f, 1.0f, 20.0f);
    g_cfg.empoweredHealRatio  = ReadIniFloat(chosen, "EmpoweredHealRatio",  1.00f, 0.0f, 10.0f);
    g_cfg.enableHUD           = ReadIniInt(chosen,   "EnableHUD",           1) ? 1 : 0;
    g_cfg.hudWidthSpaces      = ClampHudWidthSpaces(ReadIniInt(chosen, "HUDWidthSpaces", 38));
    g_cfg.enableLogging       = ReadIniInt(chosen,   "EnableLogging",       1) ? 1 : 0;
}

// ---------------------------------------------------------------------------
// Race Identification Helper (MSVC x64 std::string SSO vs heap ptr)
// ---------------------------------------------------------------------------
static int MsvcStringEquals(const uint8_t* strObj, const char* expected) {
    if (!strObj || !expected || !expected[0]) return 0;
    size_t expectedLen = strlen(expected);
    size_t size = *(const size_t*)(strObj + 0x10);
    size_t cap  = *(const size_t*)(strObj + 0x18);
    if (size != expectedLen || size > 256 || cap < size || cap > 65536) return 0;
    const char* ptr = (cap >= 16) ? *(const char* const*)strObj : (const char*)strObj;
    if (!ptr) return 0;
    return memcmp(ptr, expected, expectedLen) == 0;
}

static int IsImmortalCharacter(void* ch, void** outRaceData) {
    if (outRaceData) *outRaceData = NULL;
    if (!ch) return 0;
    uint8_t* c = (uint8_t*)ch;
    uint8_t* raceData = *(uint8_t**)(c + OFF_CHAR_RACEDATA);
    if (!raceData) return 0;
    uint8_t* gameData = *(uint8_t**)(raceData + OFF_RACE_GAMEDATA);
    if (!gameData) return 0;

    if (MsvcStringEquals(gameData + OFF_GAMEDATA_STRINGID, g_cfg.raceStringID) ||
        MsvcStringEquals(gameData + OFF_GAMEDATA_NAME,     g_cfg.raceName)) {
        if (outRaceData) *outRaceData = raceData;
        return 1;
    }
    return 0;
}

// ---------------------------------------------------------------------------
// Detours
// ---------------------------------------------------------------------------
static int __fastcall Hook_CharacterHitBy(void* victim, int hitType, Damages* dmg,
                                          void* attacker, void* weapon, int arg6) {
    if (!g_cfg.enabled || g_inReflect || !victim || !dmg) {
        return g_origHitBy(victim, hitType, dmg, attacker, weapon, arg6);
    }

    // 1. Refresh victim's Spring 10s decay timer on ANY incoming melee attack
    //    (including blocked & dodged attacks!).
    void* victimRace = NULL;
    if (IsImmortalCharacter(victim, &victimRace) && g_stateLockReady) {
        EnterCriticalSection(&g_stateLock);
        CharacterState* vs = GetOrCreateStateLocked(victim, victimRace);
        if (vs) RefreshSpringTimer(vs);
        LeaveCriticalSection(&g_stateLock);
    }

    // 2. Check if attacker is 不灭之躯 for outgoing melee damage scaling,
    //    empowered strike, and low-HP lifesteal.
    void* attackerRace = NULL;
    int attackerIsImmortal = (attacker && attacker != victim) ? IsImmortalCharacter(attacker, &attackerRace) : 0;

    Damages localDmg = *dmg;
    Damages* passDmg = dmg;
    int empowerActive = 0;

    if (attackerIsImmortal && g_stateLockReady) {
        float mult = 1.0f;
        EnterCriticalSection(&g_stateLock);
        CharacterState* as = GetOrCreateStateLocked(attacker, attackerRace);
        if (as) mult = ComputeOutgoingMeleeMult(as, &g_cfg, &empowerActive);
        LeaveCriticalSection(&g_stateLock);

        if (mult != 1.0f) {
            ScaleDamages(&localDmg, mult);
            passDmg = &localDmg;
        }
    }

    AttackContext ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.victim          = victim;
    ctx.attacker        = attacker;
    ctx.isMelee         = 1;
    ctx.empoweredActive = empowerActive;
    ctx.hitPartIdx      = -1;
    ctx.prev            = g_attackCtx;
    g_attackCtx         = &ctx;

    int ret = g_origHitBy(victim, hitType, passDmg, attacker, weapon, arg6);

    g_attackCtx = ctx.prev;

    // 3. Post-hit handling for 不灭之躯 attacker:
    //    ret == 2 means unblocked hit (went through MedicalSystem::applyHit).
    //    ret == 5 means blocked/parried; ret == 0 means dodged/missed.
    if (attackerIsImmortal && ret == 2 && ctx.applyHitCalled && ctx.postArmorDmg > 0.0f && g_stateLockReady) {
        uint8_t* attackerMed = (uint8_t*)attacker + OFF_CHAR_MEDSYS;
        float healed = 0.0f;
        EnterCriticalSection(&g_stateLock);
        CharacterState* as = FindStateLocked(attacker);
        if (as) {
            healed = ProcessOutgoingMeleeLanded(as, attackerMed, empowerActive,
                                                ctx.postArmorDmg, ctx.actualAppliedDmg, &g_cfg);
        }
        LeaveCriticalSection(&g_stateLock);

        if (empowerActive || healed > 0.0f) {
            LogCombat("OUTGOING melee: empower=%d postDmg=%.2f applied=%.2f healAll=%.2f",
                      empowerActive, ctx.postArmorDmg, ctx.actualAppliedDmg, healed);
        }
    }

    return ret;
}

static uint8_t __fastcall Hook_CharacterHitByHarpoon(void* victim, void* shooter, void* harpoon, uint8_t flag) {
    if (g_cfg.enabled && g_cfg.rangedImmunity && !g_inReflect && victim) {
        void* victimRace = NULL;
        if (IsImmortalCharacter(victim, &victimRace)) {
            if (g_stateLockReady) {
                EnterCriticalSection(&g_stateLock);
                CharacterState* vs = GetOrCreateStateLocked(victim, victimRace);
                if (vs) RefreshSpringTimer(vs);
                LeaveCriticalSection(&g_stateLock);
            }
            LogCombat("RANGED IMMUNE: hitByHarpoon blocked on victim=%p (timer refreshed)", victim);
            // Return 0 so HarpoonManager::stickOrRecycleHarpoon cleans up projectile with zero hit/bleed/stagger.
            return 0;
        }
    }
    return g_origHitByHarpoon(victim, shooter, harpoon, flag);
}

static void* __fastcall Hook_MedicalSystemApplyHit(void* medSys, uint8_t flag, int hitType, Damages* dmg,
                                                   int* outPart, void* attacker, int* outArmor, void* harpoon) {
    if (!g_cfg.enabled || !medSys || !dmg) {
        return g_origApplyHit(medSys, flag, hitType, dmg, outPart, attacker, outArmor, harpoon);
    }

    uint8_t* m = (uint8_t*)medSys;
    void* victim = *(void**)(m + OFF_MED_OWNER);
    int isRanged = (hitType == 6 || harpoon != NULL) ? 1 : 0;

    // Defense-in-depth for any ranged applyHit path on 不灭之躯
    void* victimRace = NULL;
    if (g_cfg.rangedImmunity && !g_inReflect && isRanged && IsImmortalCharacter(victim, &victimRace)) {
        if (g_stateLockReady) {
            EnterCriticalSection(&g_stateLock);
            CharacterState* vs = GetOrCreateStateLocked(victim, victimRace);
            if (vs) RefreshSpringTimer(vs);
            LeaveCriticalSection(&g_stateLock);
        }
        ZeroDamages(dmg);
        if (g_attackCtx) g_attackCtx->isRangedImmune = 1;
        void* res = g_origApplyHit(medSys, flag, hitType, dmg, outPart, attacker, outArmor, harpoon);
        if (g_attackCtx) g_attackCtx->isRangedImmune = 0;
        return res;
    }

    AttackContext localCtx;
    AttackContext* useCtx = g_attackCtx;
    int pushedLocal = 0;
    if (!useCtx) {
        memset(&localCtx, 0, sizeof(localCtx));
        localCtx.victim   = victim;
        localCtx.attacker = attacker;
        localCtx.isMelee  = !isRanged;
        localCtx.prev     = NULL;
        g_attackCtx       = &localCtx;
        useCtx            = &localCtx;
        pushedLocal       = 1;
    } else {
        useCtx->applyHitCalled = 1;
        if (!useCtx->attacker && attacker) useCtx->attacker = attacker;
    }

    void* ret = g_origApplyHit(medSys, flag, hitType, dmg, outPart, attacker, outArmor, harpoon);

    if (pushedLocal) {
        g_attackCtx = NULL;
    }
    return ret;
}

static void __fastcall Hook_MedicalSystemApplyDamage(void* medSys, void* part, Damages* dmg,
                                                     uint8_t flag1, uint8_t flag2, const float* dir) {
    // Pass straight through for save-load restore (flag1 != 0), disabled, or recursive reflection.
    if (!g_cfg.enabled || !medSys || !part || !dmg || g_inReflect || flag1 != 0) {
        g_origApplyDamage(medSys, part, dmg, flag1, flag2, dir);
        return;
    }

    if (g_attackCtx && g_attackCtx->isRangedImmune) {
        return; // Completely skipped
    }

    uint8_t* m = (uint8_t*)medSys;
    void* victim = *(void**)(m + OFF_MED_OWNER);
    float dPost = CalcTotalDamage(dmg);

    if (g_attackCtx) {
        g_attackCtx->postArmorDmg = dPost;
    }

    void* victimRace = NULL;
    if (!IsImmortalCharacter(victim, &victimRace) || dPost <= 0.0f || !g_stateLockReady) {
        if (g_attackCtx) g_attackCtx->actualAppliedDmg = dPost;
        g_origApplyDamage(medSys, part, dmg, flag1, flag2, dir);
        return;
    }

    int partIdx = FindPartIndexRaw(m, (const uint8_t*)part);
    float maxHp = PartEffectiveMaxHP((const uint8_t*)part);
    void* attacker = g_attackCtx ? g_attackCtx->attacker : NULL;

    IncomingHitOutcome out;
    EnterCriticalSection(&g_stateLock);
    CharacterState* vs = GetOrCreateStateLocked(victim, victimRace);
    if (vs) {
        out = ProcessIncomingEffectiveHit(vs, m, partIdx, maxHp, dmg, &g_cfg);
    } else {
        memset(&out, 0, sizeof(out));
        out.appliedDamage = dPost;
    }
    LeaveCriticalSection(&g_stateLock);

    if (g_attackCtx) {
        g_attackCtx->actualAppliedDmg = out.appliedDamage;
    }

    if (!out.skipOrigApplyDamage) {
        g_origApplyDamage(medSys, part, dmg, flag1, flag2, dir);
    }

    if (out.executedState == CYCLE_SHENG) {
        LogCombat("CYCLE SHENG: dPost=%.2f applied=%.2f reflect=%d attacker=%p",
                  out.dPost, out.appliedDamage, out.shouldReflect, attacker);
    } else if (out.executedState == CYCLE_HENG) {
        LogCombat("CYCLE HENG: dPost=%.2f zeroed & healed all limbs", out.dPost);
    } else if (out.executedState == CYCLE_CHUN) {
        LogCombat("CYCLE CHUN: dPost=%.2f applied=%.2f empowerGained=%d",
                  out.dPost, out.appliedDamage, out.gainedEmpower);
    }

    // 生 (SHENG) reflection: 100% of D_post (post-armor, pre-3s-cap) to attacker
    if (out.shouldReflect && attacker && attacker != victim) {
        uint8_t* attMed = (uint8_t*)attacker + OFF_CHAR_MEDSYS;
        if (attMed[OFF_MED_DEAD] == 0) {
            uint32_t attCount = *(const uint32_t*)(attMed + OFF_MED_PART_COUNT);
            uint8_t** attParts = *(uint8_t***)(attMed + OFF_MED_PARTS);
            if (attParts && attCount > 0 && attCount <= 64) {
                uint8_t* targetPart = NULL;
                if (partIdx >= 0 && (uint32_t)partIdx < attCount && attParts[partIdx]) {
                    targetPart = attParts[partIdx];
                } else {
                    for (uint32_t i = 0; i < attCount; ++i) {
                        if (attParts[i]) { targetPart = attParts[i]; break; }
                    }
                }
                if (targetPart) {
                    float zeroDir[3] = { 0.0f, 0.0f, 0.0f };
                    g_inReflect = 1;
                    g_origApplyDamage(attMed, targetPart, &out.reflectDmg, 0, 1, zeroDir);
                    g_inReflect = 0;
                }
            }
        }
    }
}

static void __fastcall Hook_MedicalSystemUpdate(void* medSys, float dt) {
    g_origMedUpdate(medSys, dt);

    if (!g_cfg.enabled || !medSys || !g_stateLockReady) return;
    uint8_t* m = (uint8_t*)medSys;
    void* owner = *(void**)(m + OFF_MED_OWNER);
    if (!owner) return;

    void* raceData = NULL;
    int isImm = IsImmortalCharacter(owner, &raceData);
    int isDead = (m[OFF_MED_DEAD] != 0);

    if (!isImm || isDead) {
        // Clean up dead/reused entries without locking if clearly absent
        EnterCriticalSection(&g_stateLock);
        if (FindStateLocked(owner)) {
            RemoveStateLocked(owner);
        }
        LeaveCriticalSection(&g_stateLock);
        return;
    }

    EnterCriticalSection(&g_stateLock);
    CharacterState* s = GetOrCreateStateLocked(owner, raceData);
    if (s) {
        UpdateImmortalState(s, m, dt, &g_cfg);
    }
    LeaveCriticalSection(&g_stateLock);
}

static void __fastcall Hook_MedicalSystemGetGUIData(void* medSys, void* panel, void* a3, void* a4) {
    void* prev = g_guiMedSys;
    g_guiMedSys = medSys;
    g_origMedGetGUIData(medSys, panel, a3, a4);
    g_guiMedSys = prev;
}

static void __fastcall Hook_DatapanelSetHealthText(void* panel, const MsvcStdString* caption, const MsvcStdString* tooltip) {
    if (!g_cfg.enabled || !g_cfg.enableHUD || !g_guiMedSys || !g_stateLockReady) {
        g_origSetHealthText(panel, caption, tooltip);
        return;
    }

    uint8_t* m = (uint8_t*)g_guiMedSys;
    void* owner = *(void**)(m + OFF_MED_OWNER);
    void* raceData = NULL;
    if (!IsImmortalCharacter(owner, &raceData)) {
        g_origSetHealthText(panel, caption, tooltip);
        return;
    }

    CharacterState snap;
    int hasState = 0;
    EnterCriticalSection(&g_stateLock);
    CharacterState* s = FindStateLocked(owner);
    if (s) {
        snap = *s;
        hasState = 1;
    }
    LeaveCriticalSection(&g_stateLock);

    const CharacterState* pSnap = hasState ? &snap : NULL;
    const char* origCap = GetMsvcStringCStr(caption);
    const char* origTip = GetMsvcStringCStr(tooltip);

    char capBuf[256];
    char tipBuf[768];
    FormatHealthTextCaption(pSnap, origCap, g_cfg.hudWidthSpaces, capBuf, sizeof(capBuf));
    FormatHealthTextTooltip(pSnap, &g_cfg, origTip, tipBuf, sizeof(tipBuf));

    MsvcStdString capView;
    MsvcStdString tipView;
    MakeMsvcStringView(&capView, capBuf);
    MakeMsvcStringView(&tipView, tipBuf);

    g_origSetHealthText(panel, &capView, &tipView);
}

static void __fastcall Hook_CombatAddIncomingAttacker(void* combatClass, void* attackerHand) {
    if (g_cfg.enabled && !g_inReflect && combatClass && g_stateLockReady) {
        void* victim = *(void**)((uint8_t*)combatClass + OFF_COMBAT_OWNER);
        if (victim && ((const uint8_t*)victim + OFF_CHAR_MEDSYS)[OFF_MED_DEAD] == 0) {
            void* victimRace = NULL;
            if (IsImmortalCharacter(victim, &victimRace)) {
                EnterCriticalSection(&g_stateLock);
                CharacterState* vs = FindStateLocked(victim);
                if (vs) RefreshSpringTimer(vs);
                LeaveCriticalSection(&g_stateLock);
            }
        }
    }
    g_origAddIncomingAttacker(combatClass, attackerHand);
}

static HookEntry g_hooks[] = {
    { "Character::hitBy",                kAobHitBy,               sizeof(kAobHitBy),               18, (const void*)&Hook_CharacterHitBy,                NULL, NULL, {0}, 0 },
    { "Character::hitByHarpoon",         kAobHitByHarpoon,        sizeof(kAobHitByHarpoon),        20, (const void*)&Hook_CharacterHitByHarpoon,         NULL, NULL, {0}, 0 },
    { "MedicalSystem::applyHit",         kAobApplyHit,            sizeof(kAobApplyHit),            14, (const void*)&Hook_MedicalSystemApplyHit,         NULL, NULL, {0}, 0 },
    { "MedicalSystem::applyDamage",      kAobApplyDamage,         sizeof(kAobApplyDamage),         15, (const void*)&Hook_MedicalSystemApplyDamage,      NULL, NULL, {0}, 0 },
    { "MedicalSystem::update",           kAobMedUpdate,           sizeof(kAobMedUpdate),           17, (const void*)&Hook_MedicalSystemUpdate,           NULL, NULL, {0}, 0 },
    { "MedicalSystem::getGUIData",       kAobMedGetGUIData,       sizeof(kAobMedGetGUIData),       14, (const void*)&Hook_MedicalSystemGetGUIData,       NULL, NULL, {0}, 0 },
    { "DatapanelGUI::setHealthText",     kAobSetHealthText,       sizeof(kAobSetHealthText),       18, (const void*)&Hook_DatapanelSetHealthText,        NULL, NULL, {0}, 0 },
    { "CombatClass::addIncomingAttacker", kAobAddIncomingAttacker, sizeof(kAobAddIncomingAttacker), 15, (const void*)&Hook_CombatAddIncomingAttacker,  NULL, NULL, {0}, 0 }
};

// ---------------------------------------------------------------------------
// In-Memory PE Code Section AOB Scanner & 14-byte x64 Detour Installer
// ---------------------------------------------------------------------------
static uint8_t* FindUniqueAobInMainModule(const uint8_t* pat, size_t patLen, int* outMatchCount) {
    *outMatchCount = 0;
    uint8_t* modBase = (uint8_t*)GetModuleHandleW(NULL);
    if (!modBase) return NULL;

    IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)modBase;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return NULL;
    IMAGE_NT_HEADERS64* nt = (IMAGE_NT_HEADERS64*)(modBase + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return NULL;

    IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    uint8_t* firstMatch = NULL;
    int matchCount = 0;

    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        if (!(sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        if (!(sec[i].Characteristics & IMAGE_SCN_CNT_CODE)) continue;

        uint8_t* start = modBase + sec[i].VirtualAddress;
        size_t size = sec[i].Misc.VirtualSize;
        if (sec[i].SizeOfRawData && sec[i].SizeOfRawData < size) size = sec[i].SizeOfRawData;
        if (size < patLen) continue;

        size_t limit = size - patLen;
        for (size_t off = 0; off <= limit; ++off) {
            if (start[off] == pat[0] && memcmp(start + off, pat, patLen) == 0) {
                if (!firstMatch) firstMatch = start + off;
                ++matchCount;
            }
        }
    }

    *outMatchCount = matchCount;
    return (matchCount == 1) ? firstMatch : NULL;
}

static void WriteAbsJmp14(uint8_t* dst, const void* target) {
    dst[0] = 0xFF;
    dst[1] = 0x25;
    dst[2] = 0x00;
    dst[3] = 0x00;
    dst[4] = 0x00;
    dst[5] = 0x00;
    uint64_t addr = (uint64_t)(uintptr_t)target;
    memcpy(dst + 6, &addr, 8);
}

static int InstallOneHook(HookEntry* h) {
    int matches = 0;
    uint8_t* target = FindUniqueAobInMainModule(h->aob, h->aobLen, &matches);
    if (!target) {
        LogMsg("ERROR: AOB for %s found %d matches (expected 1).", h->name, matches);
        return 0;
    }

    uint8_t* modBase = (uint8_t*)GetModuleHandleW(NULL);
    LogMsg("AOB matched %s uniquely at 0x%p (RVA=0x%llX, steal=%zu)",
           h->name, target, (unsigned long long)(target - modBase), h->stealLen);

    memcpy(h->origBytes, target, h->stealLen);

    uint8_t* tramp = (uint8_t*)VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tramp) {
        LogMsg("ERROR: VirtualAlloc failed for %s (err=%lu)", h->name, GetLastError());
        return 0;
    }

    memcpy(tramp, h->origBytes, h->stealLen);
    WriteAbsJmp14(tramp + h->stealLen, target + h->stealLen);
    FlushInstructionCache(GetCurrentProcess(), tramp, h->stealLen + 14);

    DWORD oldProt = 0;
    if (!VirtualProtect(target, h->stealLen, PAGE_EXECUTE_READWRITE, &oldProt)) {
        LogMsg("ERROR: VirtualProtect failed for %s (err=%lu)", h->name, GetLastError());
        VirtualFree(tramp, 0, MEM_RELEASE);
        return 0;
    }

    WriteAbsJmp14(target, h->detour);
    for (size_t i = 14; i < h->stealLen; ++i) {
        target[i] = 0x90; // NOP pad remainder of stolen instruction
    }

    DWORD dummy = 0;
    VirtualProtect(target, h->stealLen, oldProt, &dummy);
    FlushInstructionCache(GetCurrentProcess(), target, h->stealLen);

    h->target     = target;
    h->trampoline = tramp;
    h->installed  = 1;
    return 1;
}

static void RemoveAllHooks(void) {
    size_t n = sizeof(g_hooks) / sizeof(g_hooks[0]);
    for (size_t i = 0; i < n; ++i) {
        HookEntry* h = &g_hooks[i];
        if (!h->installed || !h->target) continue;
        DWORD oldProt = 0;
        if (VirtualProtect(h->target, h->stealLen, PAGE_EXECUTE_READWRITE, &oldProt)) {
            memcpy(h->target, h->origBytes, h->stealLen);
            DWORD dummy = 0;
            VirtualProtect(h->target, h->stealLen, oldProt, &dummy);
            FlushInstructionCache(GetCurrentProcess(), h->target, h->stealLen);
        }
        h->installed = 0;
        h->target    = NULL;
        if (h->trampoline) {
            VirtualFree(h->trampoline, 0, MEM_RELEASE);
            h->trampoline = NULL;
        }
    }
    g_origHitBy         = NULL;
    g_origHitByHarpoon  = NULL;
    g_origApplyHit      = NULL;
    g_origApplyDamage   = NULL;
    g_origMedUpdate     = NULL;
    g_origMedGetGUIData       = NULL;
    g_origSetHealthText       = NULL;
    g_origAddIncomingAttacker = NULL;
}

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------
static void InitializePlugin(const char* entrySource) {
    if (InterlockedCompareExchange(&g_initState, 1, 0) != 0) return;

    InitializeCriticalSection(&g_logLock);
    g_logLockReady = 1;
    InitializeCriticalSection(&g_stateLock);
    g_stateLockReady = 1;

    char exeDir[MAX_PATH] = {0};
    char iniPath[MAX_PATH * 2] = {0};
    GetDirOfModule(NULL, exeDir, sizeof(exeDir));
    LoadConfig(iniPath, sizeof(iniPath));
    OpenLogFile(exeDir);

    LogMsg("ImmortalBody v1.2 loaded via %s", entrySource);
    LogMsg("Config source: %s", iniPath);
    LogMsg("Params: Enabled=%d RaceStringID='%s' LowHP=%.2f/%.2f RangedImm=%d Cap=%.1fs/%.2f Spring=%.2f/%.2f hold=%.1fs decay=%.1fs Empower=%dcy/%.2fx/%.2fh EnableHUD=%d HUDWidth=%d",
           g_cfg.enabled, g_cfg.raceStringID,
           g_cfg.lowHpThreshold, g_cfg.lowHpLifestealRatio,
           g_cfg.rangedImmunity,
           g_cfg.capWindowSeconds, g_cfg.capMaxFraction,
           g_cfg.springHealPerStack, g_cfg.springDmgPerStack,
           g_cfg.springHoldSeconds, g_cfg.springDecayDuration,
           g_cfg.cyclesForEmpower, g_cfg.empoweredDmgMult, g_cfg.empoweredHealRatio,
           g_cfg.enableHUD, g_cfg.hudWidthSpaces);

    if (!g_cfg.enabled) {
        LogMsg("Disabled by configuration; no hooks installed.");
        InterlockedExchange(&g_initState, 2);
        return;
    }

    // Core 5 combat hooks: all-or-nothing so partial state cannot corrupt combat
    const size_t kCoreHooks = 5;
    for (size_t i = 0; i < kCoreHooks; ++i) {
        if (!InstallOneHook(&g_hooks[i])) {
            LogMsg("ERROR: Core hook installation failed; rolling back all hooks safely.");
            RemoveAllHooks();
            InterlockedExchange(&g_initState, 2);
            return;
        }
    }

    g_origHitBy        = (CharHitByFn)(void*)g_hooks[0].trampoline;
    g_origHitByHarpoon = (CharHitByHarpoonFn)(void*)g_hooks[1].trampoline;
    g_origApplyHit     = (MedApplyHitFn)(void*)g_hooks[2].trampoline;
    g_origApplyDamage  = (MedApplyDamageFn)(void*)g_hooks[3].trampoline;
    g_origMedUpdate    = (MedUpdateFn)(void*)g_hooks[4].trampoline;

    // Optional native HealthText HUD hooks (non-fatal if AOB fails on another game version)
    int hudOk = 0;
    if (g_cfg.enableHUD) {
        if (InstallOneHook(&g_hooks[5]) && InstallOneHook(&g_hooks[6])) {
            g_origMedGetGUIData = (MedGetGUIDataFn)(void*)g_hooks[5].trampoline;
            g_origSetHealthText = (DatapanelSetHealthTextFn)(void*)g_hooks[6].trampoline;
            hudOk = 1;
        } else {
            // Roll back partial HUD hook if only one succeeded
            for (size_t i = 5; i < 7; ++i) {
                HookEntry* h = &g_hooks[i];
                if (!h->installed || !h->target) continue;
                DWORD oldProt = 0;
                if (VirtualProtect(h->target, h->stealLen, PAGE_EXECUTE_READWRITE, &oldProt)) {
                    memcpy(h->target, h->origBytes, h->stealLen);
                    DWORD dummy = 0;
                    VirtualProtect(h->target, h->stealLen, oldProt, &dummy);
                    FlushInstructionCache(GetCurrentProcess(), h->target, h->stealLen);
                }
                h->installed = 0;
                h->target = NULL;
                if (h->trampoline) {
                    VirtualFree(h->trampoline, 0, MEM_RELEASE);
                    h->trampoline = NULL;
                }
            }
            g_cfg.enableHUD = 0;
            LogMsg("WARNING: Native HealthText HUD hooks failed; continuing with core combat hooks only.");
        }
    }

    int alertOk = 0;
    if (InstallOneHook(&g_hooks[7])) {
        g_origAddIncomingAttacker = (CombatAddIncomingAttackerFn)(void*)g_hooks[7].trampoline;
        alertOk = 1;
    } else {
        LogMsg("WARNING: Incoming-attack-alert hook failed; dodge-whiff refresh disabled.");
    }

    LogMsg("Hooks installed cleanly (core=%zu, hud=%d, alert=%d).", kCoreHooks, hudOk ? 2 : 0, alertOk);
    InterlockedExchange(&g_initState, 2);
}

static void ShutdownPlugin(void) {
    LONG state = InterlockedExchange(&g_initState, 3);
    if (state != 2) return;

    RemoveAllHooks();
    ClearAllStates();
    LogMsg("ImmortalBody unloaded cleanly (all hooks removed).");

    if (g_logFile) {
        fclose(g_logFile);
        g_logFile = NULL;
    }
    if (g_stateLockReady) {
        DeleteCriticalSection(&g_stateLock);
        g_stateLockReady = 0;
    }
    if (g_logLockReady) {
        DeleteCriticalSection(&g_logLock);
        g_logLockReady = 0;
    }
}

// ---------------------------------------------------------------------------
// Exported Entry Points (Dual-Mode)
// ---------------------------------------------------------------------------
extern "C" __declspec(dllexport) void dllStartPlugin(void) {
    InitializePlugin("Ogre:dllStartPlugin");
}

extern "C" __declspec(dllexport) void dllStopPlugin(void) {
    ShutdownPlugin();
}

extern "C" void re_kenshi_start_plugin(void) {
    InitializePlugin("RE_Kenshi:startPlugin");
}

// ---------------------------------------------------------------------------
// DllMain (minimal: save HMODULE only, never hook inside DllMain)
// ---------------------------------------------------------------------------
BOOL WINAPI DllMain(HINSTANCE hInst, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        g_hModule = hInst;
        DisableThreadLibraryCalls(hInst);
    }
    return TRUE;
}
