// MishimaSparks: native TEKKEN 8 mod loaded by the Ultimate ASI Loader (dinput8.dll).
// Milestone 3: both fighters read every frame on the game thread (our function in the fighters' ProcessEvent
// vtable slot); when a spark's electric starts, the decision is logged (perfect input, or no input data for the
// CPU / dummy side), to compare with T8Mods.log. Which actor plays which side is found at each match.
// Still read only: nothing is called in the game.
#include <windows.h>

#include <atomic>
#include <string>
#include <vector>

#include "fighters.h"
#include "game.h"
#include "hook.h"
#include "log.h"
#include "mem.h"
#include "rules.h"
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

void LogT8Mods() {
    HMODULE t8 = GetModuleHandleW(L"T8Mods.asi");
    if (!t8) t8 = GetModuleHandleW(L"dsound.dll");
    if (t8 && ModulePath(t8).find("T8Mods") != std::string::npos)
        Log("T8MODS loaded too (%s): nothing is shared with it", ModulePath(t8).c_str());
    else
        Log("T8MODS not loaded");
}

// ---- reflection (looked up once, not called yet) ------------------------------------------------------------
const char* kFunctions[] = {
    "/Script/Polaris.PolarisCharacterActor:OnPlayerMotionShift",
    "/Script/Niagara.NiagaraFunctionLibrary:SpawnSystemAttached",
    "/Script/Engine.SceneComponent:DoesSocketExist",
    "/Script/Engine.SceneComponent:SetRelativeScale3D",
    "/Script/Engine.Actor:K2_GetComponentsByClass",
    "/Script/AkAudio.AkGameplayStatics:PostEventByName",
    "/Script/Engine.KismetSystemLibrary:LoadAsset_Blocking",
};
const char* kEffects[] = {  // mishima-pewgf/mod/pewgf.json: blue, red, gold
    "/Game/Effect/Polariswork/Common/NiagaraSystem/ns_ef_cmnSpecialShot22.ns_ef_cmnSpecialShot22",
    "/Game/Effect/PolarisKGRwork/Common/NiagaraSystem/ns_ef_cmnSpecialShot22_Red.ns_ef_cmnSpecialShot22_Red",
    "/Game/Effect/PolarisV108Work/Common/NiagaraSystem/NS_EF_SpecialParticle03.NS_EF_SpecialParticle03",
};
std::atomic<uintptr_t> g_motionShift{0};

void LogReflection() {
    std::vector<std::string> paths(std::begin(kFunctions), std::end(kFunctions));
    std::vector<uintptr_t> found = ue::FindObjects(paths);
    if (found[1] && !ue::E.fieldName) {
        std::string r;
        bool ok = ue::FindFieldLayout(found[1], "SystemTemplate", r);
        Log("FFIELD_LAYOUT %s %s", ok ? "found:" : "NOT FOUND:", r.c_str());
    }
    g_motionShift = found[0];
    for (size_t i = 0; i < paths.size(); ++i) {
        if (!found[i]) {
            Log("REFLECTION_MISSING %s", paths[i].c_str());
            continue;
        }
        Log("UFUNCTION %s = %#llx parms_size=%#x", paths[i].c_str(), U(found[i]),
            RdOr<uint16_t>(found[i] + ue::kFuncParmsSize, 0));
        if (i == 0)
            for (const ue::Param& p : ue::Params(found[i]))
                Log("UFUNCTION_PARAM %s %s @%#x size %#x", p.name.c_str(), p.type.c_str(), p.offset, p.size);
    }
}

void LogEffects() {
    std::vector<std::string> paths(std::begin(kEffects), std::end(kEffects));
    std::vector<uintptr_t> found = ue::FindObjects(paths);
    for (size_t i = 0; i < paths.size(); ++i)
        Log("NIAGARA_SYSTEM %s %s", found[i] ? "loaded" : "not loaded", paths[i].c_str());
}

// ---- game thread ----------------------------------------------------------------------------------------------
std::atomic<int> g_decisions[16][2];  // per rule: spark, no spark (this match)

std::string Inputs(const track::History& h, int n) {
    std::string out;
    for (int i = 0; i < n && i < h.n; ++i) out += (i ? " " : "") + track::Show(h.w[i]);
    return out;
}

// The spark decision when a rule's electric starts: a perfect input with the rule's button, or no input data at
// all (CPU / dummy: T8Mods plays the effect on every electric then).
void OnMoveChange(int side, uint32_t frame, uint32_t from, uint32_t to, const track::History& h) {
    fighters::NoteMoveChange(side, frame);
    if (!rules::IsRuleMove(to)) return;
    fighters::Actor actor;
    bool confirmed = fighters::SideActor(side, actor);
    const rules::Rule* r = nullptr;
    if (confirmed) {
        r = rules::Find(actor.cls, to);
    } else {
        for (const std::string& cls : fighters::PresentClasses())
            if ((r = rules::Find(cls, to)) != nullptr) break;
    }
    if (!r) return;
    rules::Decision d = rules::Decide(*r, h.w, h.n);
    ++g_decisions[rules::Index(r)][d.spark ? 0 : 1];
    Log("DECISION %s %s P%d frame %u %u -> %u: %s%s | inputs, newest first: %s", d.spark ? "SPARK   " : "NO_SPARK", r->key,
        side + 1, frame, from, to,
        d.noInputData ? "no input data (CPU or dummy)"
        : d.pressed   ? (r->button == track::BUTTON_3 ? "perfect f,n,df+3" : "perfect f,n,df+2")
                      : "not a perfect input",
        confirmed ? "" : " [sides not known yet: matched on the classes present]", Inputs(h, 6).c_str());
}

track::Tracker g_tracker("MOVE", &OnMoveChange);
std::atomic<int> g_motionLogged{0};

void OnFighterEvent(uintptr_t self, uintptr_t function, uintptr_t parms) {
    uintptr_t players[2];
    if (!game::Players(g_rootStorage, g_off, players)) return;
    g_tracker.Sample(players, g_off);
    if (function && function == g_motionShift.load(std::memory_order_relaxed)) {
        uint32_t frames[2] = {g_tracker.LastFrame(0), g_tracker.LastFrame(1)};
        fighters::NoteMotionShift(self, frames);
        if (g_motionLogged.fetch_add(1) < 12) {
            uint8_t bytes[16] = {};
            SafeCopy(bytes, parms, sizeof bytes);
            char hex[64] = "";
            for (int i = 0; i < 16; ++i) snprintf(hex + i * 3, 4, "%02x ", bytes[i]);
            Log("MOTION_SHIFT on %s parms %s| P1 move %u frame %u, P2 move %u frame %u", ue::ObjName(self).c_str(), hex,
                RdOr<uint32_t>(players[0] + g_off.move, 0), frames[0], RdOr<uint32_t>(players[1] + g_off.move, 0),
                frames[1]);
        }
    }
}

// ---- watch thread ---------------------------------------------------------------------------------------------
void SetupMatch(const uintptr_t players[2], bool first) {
    std::vector<fighters::Actor> actors = fighters::FindActors();
    for (const fighters::Actor& a : actors) {
        uintptr_t vt = RdOr<uintptr_t>(a.obj, 0);
        std::string r;
        bool ok = hook::HookProcessEvent(g_exe, vt, ue::E.peSlot, r);
        Log("FIGHTER %s (%s) = %#llx vtable_rva=%#llx hook: %s%s", a.name.c_str(), a.cls.c_str(), U(a.obj), Rva(vt),
            ok ? "" : "FAILED ", r.c_str());
    }
    fighters::Reset(actors);
    if (first) LogReflection();
    fighters::LogRootRefs(RdOr<uintptr_t>(g_rootStorage, 0));
    fighters::MapByPlayerRefs(players);
    if (first) {
        fighters::LogActorProperties(actors);
        LogEffects();
    }
    if (!fighters::Resolved()) Log("SIDES not known yet: decisions match rules on the classes present until then");
}

void LogDecisions() {
    const auto& all = rules::All();
    for (size_t i = 0; i < all.size(); ++i) {
        int s = g_decisions[i][0].exchange(0), n = g_decisions[i][1].exchange(0);
        if (s || n) Log("DECISIONS %s (%s %s): spark %d, no spark %d", all[i].key, all[i].fighter, all[i].what, s, n);
    }
}

void WatchMatches() {
    bool inMatch = false, active = false, first = true;
    for (;;) {
        uintptr_t players[2] = {};
        bool now = game::Players(g_rootStorage, g_off, players);
        bool running = now && RdOr<uint32_t>(players[0] + g_off.frame, 0) != 0;
        if (now && !inMatch) Log("MATCH_FOUND root=%#llx (loading)", U(RdOr<uintptr_t>(g_rootStorage, 0)));
        if (running && !active) {
            Log("MATCH_RUNNING frame=%u", RdOr<uint32_t>(players[0] + g_off.frame, 0));
            if (first) LogT8Mods();
            Sleep(500);  // fighters finish spawning
            if (game::Players(g_rootStorage, g_off, players)) SetupMatch(players, first);
            first = false;
        }
        if (!now && inMatch) {
            Log("MATCH_LEFT hook_calls=%llu hook_faults=%llu", static_cast<unsigned long long>(hook::Calls()),
                static_cast<unsigned long long>(hook::Faults()));
            g_tracker.LogStatsAndReset();
            LogDecisions();
            fighters::LogVotes();
        }
        inMatch = now;
        active = running;
        Sleep(100);
    }
}

DWORD WINAPI MainThread(LPVOID) {
    LogOpen(g_self);
    Log("START %s v%s - %s", MS_NAME, MS_VERSION, MS_STAGE);
    if (!LoadModule(GetModuleHandleW(nullptr), g_exe)) {
        Log("ERROR cannot read the game exe's headers: stopping");
        return 0;
    }
    LogGameAndLoaders();

    std::string r;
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
        list += std::string(list.empty() ? "" : ", ") + rule.key + "=" + rule.cls + ":" + std::to_string(rule.move);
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
