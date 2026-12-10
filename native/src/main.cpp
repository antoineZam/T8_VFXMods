// MishimaSparks: native TEKKEN 8 mod loaded by the Ultimate ASI Loader (dinput8.dll): the Mishima sparks of
// mishima-pewgf without T8VFX or T8Mods.
// Both fighters are read every frame on the game thread (our function in the fighters' ProcessEvent vtable slot).
// When a spark's electric starts on a perfect input (or on the CPU / dummy side, which has no input data), the
// Niagara effect is attached to the fighter's socket and re-spawned on the spark's timing, with its sound.
// Settings: MishimaSparks.ini (re-read when saved). Log: MishimaSparks.log, only with log = 1 in the ini.
#include <windows.h>

#include <atomic>
#include <string>
#include <vector>

#include "effects.h"
#include "fighters.h"
#include "game.h"
#include "hook.h"
#include "log.h"
#include "mem.h"
#include "rules.h"
#include "settings.h"
#include "track.h"
#include "ue.h"
#include "version.h"

using namespace ms;

namespace {

HMODULE g_self;
Module g_exe;
uintptr_t g_rootStorage;
const game::Offsets g_off{};

std::string Narrow(const std::wstring& w) {
    std::string s;
    for (wchar_t c : w) s.push_back(c < 128 ? static_cast<char>(c) : '?');
    return s;
}

unsigned long long Rva(uintptr_t a) { return g_exe.Contains(a) ? a - g_exe.base : 0; }
unsigned long long U(uintptr_t a) { return static_cast<unsigned long long>(a); }

std::string ModulePath(HMODULE m) {
    wchar_t p[MAX_PATH] = {};
    GetModuleFileNameW(m, p, MAX_PATH);
    return Narrow(p);
}

std::string FileVersion(HMODULE m) {
    wchar_t p[MAX_PATH] = {};
    GetModuleFileNameW(m, p, MAX_PATH);
    DWORD dummy, size = GetFileVersionInfoSizeW(p, &dummy);
    std::vector<char> buf(size ? size : 1);
    VS_FIXEDFILEINFO* fi = nullptr;
    UINT len = 0;
    if (!size || !GetFileVersionInfoW(p, 0, size, buf.data()) ||
        !VerQueryValueW(buf.data(), L"\\", reinterpret_cast<void**>(&fi), &len) || !fi)
        return "?";
    char v[64];
    snprintf(v, sizeof v, "%u.%u.%u.%u", HIWORD(fi->dwFileVersionMS), LOWORD(fi->dwFileVersionMS),
             HIWORD(fi->dwFileVersionLS), LOWORD(fi->dwFileVersionLS));
    return v;
}

void LogGameAndLoaders() {
    Log("GAME exe=%s pid=%lu base=%#llx image_size=%#llx stamp=%#x build=%s", ModulePath(nullptr).c_str(),
        GetCurrentProcessId(), U(g_exe.base), U(g_exe.size), g_exe.stamp,
        *game::BuildName(g_exe) ? game::BuildName(g_exe) : "unknown (not one this version was made on)");
    if (HMODULE loader = GetModuleHandleW(L"dinput8.dll"))
        Log("ASI_LOADER %s version %s", ModulePath(loader).c_str(), FileVersion(loader).c_str());
    else
        Log("ASI_LOADER dinput8.dll not loaded (this .asi was loaded by something else)");
    Log("SELF %s", ModulePath(g_self).c_str());
}

std::atomic<bool> g_t8mods{false};  // T8VFX's T8Mods is loaded too
// Safe mode: on a TEKKEN build this version was not made on, no effect until the player data looks right.
std::atomic<bool> g_effectsAllowed{false};
bool g_knownBuild = false;
bool g_exeLoaded = false;  // g_exe read (its build can be logged)

// T8VFX installs T8Mods as T8Mods.asi (with an ASI loader) or as dsound.dll next to the game exe, with its
// T8Mods.rules / T8Mods.ini beside it (the system's dsound.dll lives elsewhere).
void FindT8Mods() {
    HMODULE t8 = GetModuleHandleW(L"T8Mods.asi");
    if (!t8) {
        HMODULE ds = GetModuleHandleW(L"dsound.dll");
        wchar_t p[MAX_PATH] = {};
        if (ds && GetModuleFileNameW(ds, p, MAX_PATH)) {
            std::wstring dir(p);
            dir.resize(dir.find_last_of(L"\\/") + 1);
            if (GetFileAttributesW((dir + L"T8Mods.rules").c_str()) != INVALID_FILE_ATTRIBUTES ||
                GetFileAttributesW((dir + L"T8Mods.ini").c_str()) != INVALID_FILE_ATTRIBUTES)
                t8 = ds;
        }
    }
    g_t8mods = t8 != nullptr;
    if (t8)
        Log("T8MODS loaded too (%s): it shows its own spark on Kazuya and Devil Jin; %s", ModulePath(t8).c_str(),
            settings::Current().t8vfxKeeps ? "those two are left to it (t8vfx_keeps_kazuya_devil_jin = 1)"
                                           : "ours show too (t8vfx_keeps_kazuya_devil_jin = 0)");
    else
        Log("T8MODS not loaded");
}

// ---- game thread ----------------------------------------------------------------------------------------------
std::atomic<int> g_decisions[16][2];  // per rule: spark, no spark (this match)
std::atomic<int> g_replayedDecisions{0};  // electrics played again after a rollback, same outcome (this match)
struct LastDecision {  // game thread only
    bool valid = false;
    uint32_t frame = 0, move = 0;
    bool spark = false;
};
LastDecision g_lastDecision[2];

std::string Inputs(const track::History& h, int n) {
    std::string out;
    for (int i = 0; i < n && i < h.n; ++i) out += (i ? " " : "") + track::Show(h.w[i]);
    return out;
}

// The spark decision when a rule's electric starts on a side: a perfect input with the rule's button, or no input
// data at all (CPU / dummy: T8Mods plays the effect on every electric then).
void OnMoveChange(int side, uint32_t frame, uint32_t from, uint32_t to, const track::History& h) {
    if (!rules::IsRuleMove(to)) return;
    fighters::Actor actor;
    if (!fighters::SideActor(side, actor)) {
        Log("DECISION skipped: P%d's fighter is not known yet (move %u)", side + 1, to);
        return;
    }
    const rules::Rule* r = rules::Find(actor.cls, to);
    if (!r) return;
    rules::Decision d = rules::Decide(*r, h.w, h.n);
    // The same electric played again after a rollback (same side, frame and move): decided once. If the outcome
    // changes (the game corrected the inputs it had guessed), the new one applies.
    LastDecision& last = g_lastDecision[side];
    bool replay = last.valid && last.frame == frame && last.move == to;
    if (replay && last.spark == d.spark) {
        ++g_replayedDecisions;
        return;
    }
    last = {true, frame, to, d.spark};
    if (!replay) ++g_decisions[rules::Index(r)][d.spark ? 0 : 1];
    bool leftToT8Mods = d.spark && r->t8vfxHasIt && g_t8mods && settings::Current().t8vfxKeeps;
    bool safeMode = d.spark && !g_effectsAllowed;
    Log("DECISION %s %s P%d frame %u %u -> %u: %s%s | inputs, newest first: %s%s", d.spark ? "SPARK   " : "NO_SPARK",
        r->key, side + 1, frame, from, to,
        d.noInputData ? "no input data (CPU or dummy)"
        : d.pressed   ? (r->button == track::BUTTON_3 ? "perfect f,n,df+3" : "perfect f,n,df+2")
                      : "not a perfect input",
        replay ? " (changed after a rollback)" : "", Inputs(h, 6).c_str(),
        leftToT8Mods ? " | left to T8Mods (its own spark)"
        : safeMode   ? " | SAFE MODE: no effect on this TEKKEN build until the player data is checked"
                     : "");
    if (d.spark && !leftToT8Mods && !safeMode)
        effects::OnSpark(side, rules::Index(r), frame, to);
    else if (replay)
        effects::Cancel(side);
}

void OnNewFrame(int side, uint32_t frame, uint32_t move) {
    effects::OnFrame(side, frame, move);
    if (side == 0) effects::GameTick();  // loads an effect that is not in memory, if one is waiting
}

track::Tracker g_tracker("MOVE", &OnMoveChange, &OnNewFrame);

void OnFighterEvent(uintptr_t self, uintptr_t /*function*/, uintptr_t /*parms*/) {
    fighters::OnActorEvent(self);
    uintptr_t players[2];
    if (game::Players(g_rootStorage, g_off, players)) g_tracker.Sample(players, g_off);
}

// ---- watch thread ---------------------------------------------------------------------------------------------
void SetupMatch(bool first) {
    std::vector<fighters::Actor> actors = fighters::FindActors();
    for (const fighters::Actor& a : actors) {
        uintptr_t vt = RdOr<uintptr_t>(a.obj, 0);
        std::string r;
        bool ok = hook::HookProcessEvent(g_exe, vt, ue::E.peSlot, r);
        Log("FIGHTER %s (%s) = %#llx vtable_rva=%#llx hook: %s%s", a.name.c_str(), a.cls.c_str(), U(a.obj), Rva(vt),
            ok ? "" : "FAILED ", r.c_str());
    }
    (void)first;
    // Reflection first: reading a class's or a function's properties needs the FField layout. Whatever failed is
    // tried again at the next match.
    static bool layoutOk = false, fightersOk = false, effectsOk = false;
    std::string r;
    if (!layoutOk) {
        uintptr_t fn = ue::FindObjects({"/Script/Niagara.NiagaraFunctionLibrary:SpawnSystemAttached"})[0];
        layoutOk = fn && ue::FindFieldLayout(fn, "SystemTemplate", r);
        Log("FFIELD_LAYOUT %s %s", layoutOk ? "found:" : "NOT FOUND (tried again at the next match):",
            fn ? r.c_str() : "SpawnSystemAttached not found");
        if (!layoutOk) return;
    }
    if (!fightersOk) {
        fightersOk = fighters::Init(r);
        Log("FIGHTERS_INIT %s %s", fightersOk ? "ok:" : "FAILED (tried again at the next match):", r.c_str());
    }
    if (!effectsOk) {
        effectsOk = effects::Init(r);
        Log("EFFECTS_INIT %s %s", effectsOk ? "ok:" : "FAILED (decisions only; tried again at the next match):",
            r.c_str());
    }
    effects::ResolveSystems();
}

void LogDecisions() {
    const auto& all = rules::All();
    for (size_t i = 0; i < all.size(); ++i) {
        int s = g_decisions[i][0].exchange(0), n = g_decisions[i][1].exchange(0);
        if (s || n) Log("DECISIONS %s (%s %s): spark %d, no spark %d", all[i].key, all[i].fighter, all[i].what, s, n);
    }
    if (int r = g_replayedDecisions.exchange(0)) Log("DECISIONS %d electric(s) played again after a rollback, decided once", r);
}

// The player data check, once it has enough frames: on a known build it is only logged; on an unknown one the
// effects wait for it (and stay off if the data does not look right).
void JudgePlayerData() {
    static bool judged = false;
    if (judged) return;
    track::DataCheck c = g_tracker.Check();
    track::DataVerdict v = track::Judge(c);
    if (v == track::DataVerdict::NotYet) return;
    judged = true;
    bool good = v == track::DataVerdict::Good;
    if (g_knownBuild)
        Log("DATA_CHECK %s: %s", good ? "the player data looks right" : "UNEXPECTED on this known build (effects stay on)",
            track::Describe(c).c_str());
    else if (good) {
        g_effectsAllowed = true;
        Log("DATA_CHECK the player data looks right on this TEKKEN build: effects on (%s)", track::Describe(c).c_str());
    } else
        Log("SAFE_MODE the player data does not look right on this TEKKEN build (%s): no effect until MishimaSparks is "
            "updated for it; decisions are still logged", track::Describe(c).c_str());
}

void WatchMatches() {
    bool inMatch = false, active = false, first = true;
    for (;;) {
        JudgePlayerData();
        std::string r;
        if (settings::ReloadIfChanged(r)) {
            bool logOn = settings::Current().log;
            if (logOn && LogEnable(true)) {  // switched on while the game runs: the lines before it were not written
                Log("START %s v%s - %s (log switched on while the game runs)", MS_NAME, MS_VERSION, MS_STAGE);
                if (g_exeLoaded) LogGameAndLoaders();
                Log("STATE %s; %s", g_knownBuild ? "known TEKKEN build" : "unknown TEKKEN build",
                    g_effectsAllowed ? "effects on" : "SAFE MODE (effects held)");
            }
            Log("SETTINGS %s", r.c_str());
            if (!logOn && LogIsOn()) {
                Log("LOG switched off (log = 0 in MishimaSparks.ini)");
                LogEnable(false);
            }
            g_tracker.SetLogMoves(settings::Current().logMoves);
            if (!first) effects::ResolveSystems();
        }
        fighters::ScanComponents();
        if (effects::TakeResolveRequest()) effects::ResolveSystems();
        uintptr_t players[2] = {};
        bool now = game::Players(g_rootStorage, g_off, players);
        bool running = now && RdOr<uint32_t>(players[0] + g_off.frame, 0) != 0;
        if (now && !inMatch) Log("MATCH_FOUND root=%#llx (loading)", U(RdOr<uintptr_t>(g_rootStorage, 0)));
        if (running && !active) {
            Log("MATCH_RUNNING frame=%u", RdOr<uint32_t>(players[0] + g_off.frame, 0));
            if (first) FindT8Mods();
            Sleep(500);  // fighters finish spawning
            SetupMatch(first);
            first = false;
        }
        if (!now && inMatch) {
            Log("MATCH_LEFT hook_calls=%llu hook_faults=%llu", static_cast<unsigned long long>(hook::Calls()),
                static_cast<unsigned long long>(hook::Faults()));
            g_tracker.LogStatsAndReset();
            LogDecisions();
            effects::LogStats();
        }
        inMatch = now;
        active = running;
        Sleep(100);
    }
}

DWORD WINAPI MainThread(LPVOID) {
    LogInit(g_self);
    std::string r;
    settings::Load(ModDir() + ModStem() + L".ini", r);  // written with the defaults if missing
    LogEnable(settings::Current().log);                 // MishimaSparks.log only with log = 1
    Log("START %s v%s - %s", MS_NAME, MS_VERSION, MS_STAGE);
    if (!LoadModule(GetModuleHandleW(nullptr), g_exe)) {
        Log("ERROR cannot read the game exe's headers: stopping");
        return 0;
    }
    g_exeLoaded = true;
    LogGameAndLoaders();
    g_knownBuild = *game::BuildName(g_exe) != 0;
    g_effectsAllowed = g_knownBuild;
    if (!g_knownBuild)
        Log("SAFE_MODE this TEKKEN 8 build is not one this version was made on: sparks wait until the player data is "
            "checked in the first match (a few seconds of play)");
    Log("SETTINGS %s", r.c_str());
    g_tracker.SetLogMoves(settings::Current().logMoves);

    bool globals = ue::FindGlobals(g_exe, r);
    Log("UE_GLOBALS %s", r.c_str());
    g_rootStorage = game::FindRootStorage(g_exe, r);
    Log("BATTLE_ROOT %s", g_rootStorage ? r.c_str() : ("NOT FOUND: " + r).c_str());
    if (!globals || !g_rootStorage) {
        Log("ERROR engine globals or battle root not found: stopping");
        return 0;
    }
    DWORD t0 = GetTickCount();
    while (!ue::Ready(r)) {
        if (GetTickCount() - t0 > 10 * 60 * 1000) {
            Log("UE_NOT_READY after 10 minutes: %s", r.c_str());
            return 0;
        }
        Sleep(250);
    }
    Log("UE_READY after %lu ms: %d objects, GUObjectArray rva %#llx, FNamePool rva %#llx", GetTickCount() - t0,
        ue::NumObjects(), Rva(ue::E.objects), Rva(ue::E.names));
    if (!ue::FindProcessEvent(g_exe, r)) {
        Log("ERROR ProcessEvent NOT FOUND: %s: stopping", r.c_str());
        return 0;
    }
    Log("PROCESS_EVENT %s", r.c_str());
    std::string list;
    for (const rules::Rule& rule : rules::All())
        list += std::string(list.empty() ? "" : ", ") + rule.key + "=" + rule.cls + ":" + std::to_string(rule.move) + "@" +
                rule.socket;
    Log("RULES %zu: %s", rules::All().size(), list.c_str());

    hook::SetCallback(&OnFighterEvent);
    WatchMatches();
    return 0;
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = module;
        DisableThreadLibraryCalls(module);
        HMODULE pinned;  // never unloaded while our threads run
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           reinterpret_cast<LPCWSTR>(&DllMain), &pinned);
        if (HANDLE t = CreateThread(nullptr, 0, MainThread, nullptr, 0, nullptr)) CloseHandle(t);
    }
    return TRUE;
}
