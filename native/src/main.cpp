// MishimaSparks: native TEKKEN 8 mod loaded by the Ultimate ASI Loader (dinput8.dll).
// Milestone 2: both fighters' move, frame and input read every frame, move changes logged. Two sources side by
// side, to compare: HOOK (game thread, our function in the fighters' ProcessEvent vtable slot) and POLL (a thread
// reading every millisecond, as probe.py does). Still read only: nothing is called in the game.
#include <windows.h>
#include <timeapi.h>

#include <algorithm>
#include <atomic>
#include <string>
#include <vector>

#include "game.h"
#include "hook.h"
#include "log.h"
#include "mem.h"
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
    "/Script/Engine.Actor:ReceiveTick",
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
std::atomic<uintptr_t> g_receiveTick{0};

void LogReflection() {
    std::vector<std::string> paths(std::begin(kFunctions), std::end(kFunctions));
    std::vector<uintptr_t> found = ue::FindObjects(paths);
    if (found[1] && !ue::E.fieldName) {
        std::string r;
        bool ok = ue::FindFieldLayout(found[1], "SystemTemplate", r);
        Log("FFIELD_LAYOUT %s %s", ok ? "found:" : "NOT FOUND:", r.c_str());
    }
    g_receiveTick = found[0];
    for (size_t i = 0; i < paths.size(); ++i)
        if (found[i])
            Log("UFUNCTION %s = %#llx parms_size=%#x", paths[i].c_str(), U(found[i]),
                RdOr<uint16_t>(found[i] + ue::kFuncParmsSize, 0));
        else
            Log("REFLECTION_MISSING %s", paths[i].c_str());
}

void LogEffects() {
    std::vector<std::string> paths(std::begin(kEffects), std::end(kEffects));
    std::vector<uintptr_t> found = ue::FindObjects(paths);
    for (size_t i = 0; i < paths.size(); ++i)
        Log("NIAGARA_SYSTEM %s %s", found[i] ? "loaded" : "not loaded", paths[i].c_str());
}

// ---- game thread: the hook's callback -----------------------------------------------------------------------
track::Tracker g_hookTracker("HOOK");

// Which functions ProcessEvent runs on the fighters, during the first 600 frames after the hook went in.
struct FnCount {
    std::atomic<uintptr_t> fn{0};
    std::atomic<uint64_t> count{0};
};
constexpr int kHist = 64;
FnCount g_hist[kHist];
std::atomic<bool> g_histOpen{true}, g_histLogged{false};
constexpr uint64_t kHistFrames = 600;

void CountFunction(uintptr_t fn) {
    for (FnCount& e : g_hist) {
        uintptr_t cur = e.fn.load(std::memory_order_relaxed);
        if (cur == fn) {
            ++e.count;
            return;
        }
        if (!cur) {
            e.fn = fn;
            e.count = 1;
            return;
        }
    }
}

void OnFighterEvent(uintptr_t /*self*/, uintptr_t function) {
    if (g_histOpen.load(std::memory_order_relaxed)) {
        CountFunction(function);
        if (g_hookTracker.Frames(0) >= kHistFrames) g_histOpen = false;
    }
    uintptr_t players[2];
    if (game::Players(g_rootStorage, g_off, players)) g_hookTracker.Sample(players, g_off);
}

void LogHistogram() {
    if (g_histLogged.exchange(true)) return;
    g_histOpen = false;
    uint64_t frames = g_hookTracker.Frames(0);
    std::vector<std::pair<uint64_t, uintptr_t>> rows;
    for (FnCount& e : g_hist)
        if (e.fn) rows.push_back({e.count.load(), e.fn.load()});
    std::sort(rows.begin(), rows.end(), [](auto& a, auto& b) { return a.first > b.first; });
    Log("PE_FUNCTIONS on the fighters over %llu frames of P1 (%zu functions):", static_cast<unsigned long long>(frames),
        rows.size());
    for (size_t i = 0; i < rows.size() && i < 16; ++i)
        Log("PE_FUNCTION %8llu calls (%.2f per frame) %s%s", static_cast<unsigned long long>(rows[i].first),
            frames ? double(rows[i].first) / frames : 0.0, ue::PathName(rows[i].second).c_str(),
            rows[i].second == g_receiveTick ? "  <- Actor:ReceiveTick" : "");
}

// ---- polling thread (as probe.py: read every millisecond) ---------------------------------------------------
DWORD WINAPI PollThread(LPVOID) {
    timeBeginPeriod(1);
    track::Tracker poll("POLL");
    bool active = false;
    for (;;) {
        uintptr_t players[2];
        if (game::Players(g_rootStorage, g_off, players) && RdOr<uint32_t>(players[0] + g_off.frame, 0)) {
            poll.Sample(players, g_off);
            active = true;
            Sleep(1);
        } else {
            if (active) poll.LogStatsAndReset();
            active = false;
            Sleep(50);
        }
    }
}

// ---- match setup (watch thread) -----------------------------------------------------------------------------
struct Fighter {
    uintptr_t obj;
    std::string name, cls;
};

std::vector<Fighter> FighterActors() {
    std::vector<Fighter> out;
    int n = ue::NumObjects();
    for (int i = 0; i < n; ++i) {
        uintptr_t o = ue::ObjectAt(i);
        if (!o) continue;
        std::string cls = ue::ClassName(o);
        if (cls.rfind("BP_Character_", 0) != 0 || cls.find("_Component") != std::string::npos) continue;
        std::string name = ue::ObjName(o);
        if (name.rfind("Default__", 0) == 0) continue;
        out.push_back({o, name, cls});
    }
    return out;
}

// The qwords of [start, start + size) read 0x200 bytes at a time (an unreadable piece is skipped), as
// (offset from start, value).
std::vector<std::pair<size_t, uintptr_t>> Qwords(uintptr_t start, size_t size) {
    std::vector<std::pair<size_t, uintptr_t>> out;
    uintptr_t chunk[0x40];
    for (size_t off = 0; off < size; off += sizeof chunk)
        if (SafeCopy(chunk, start + off, sizeof chunk))
            for (size_t i = 0; i < 0x40; ++i) out.push_back({off + i * 8, chunk[i]});
    return out;
}

// Where the player structs and the fighter actors point to each other (to know which actor is P1 / P2).
void LogLinks(const uintptr_t players[2], const std::vector<Fighter>& fighters) {
    const size_t kActorScan = 0x4000, kPlayerScan = 0x4000, kBack = 0x100;
    for (int s = 0; s < 2; ++s) {
        uintptr_t p = players[s];
        uintptr_t before = RdOr<uintptr_t>(p - 0x90, 0);
        Log("PLAYER P%d = %#llx move=%u frame=%u input=%#x move_frame=%u; qword at -0x90 = %#llx (rva %#llx)", s + 1, U(p),
            RdOr<uint32_t>(p + g_off.move, 0), RdOr<uint32_t>(p + g_off.frame, 0), RdOr<uint32_t>(p + g_off.input, 0),
            RdOr<uint32_t>(p + g_off.moveFrame, 0), U(before), Rva(before));
    }
    std::vector<std::pair<size_t, uintptr_t>> playerMem[2] = {Qwords(players[0] - kBack, kPlayerScan + kBack),
                                                               Qwords(players[1] - kBack, kPlayerScan + kBack)};
    for (const Fighter& f : fighters) {
        int hits = 0;
        for (auto& [off, v] : Qwords(f.obj, kActorScan))
            for (int s = 0; s < 2 && hits < 12; ++s)
                if (v >= players[s] - kBack && v < players[s] + kBack) {
                    Log("LINK %s+%#zx -> P%d%+lld", f.name.c_str(), off, s + 1, static_cast<long long>(v - players[s]));
                    ++hits;
                }
        for (int s = 0; s < 2; ++s)
            for (auto& [off, v] : playerMem[s])
                if (v == f.obj && hits < 24) {
                    Log("LINK P%d%+lld -> %s", s + 1, static_cast<long long>(off) - static_cast<long long>(kBack),
                        f.name.c_str());
                    ++hits;
                }
        if (!hits) Log("LINK none found for %s", f.name.c_str());
    }
}

void SetupMatch(const uintptr_t players[2], bool first) {
    std::vector<Fighter> fighters = FighterActors();
    for (const Fighter& f : fighters) {
        uintptr_t vt = RdOr<uintptr_t>(f.obj, 0);
        std::string r;
        bool ok = hook::HookProcessEvent(g_exe, vt, ue::E.peSlot, r);
        Log("FIGHTER %s (%s) = %#llx vtable_rva=%#llx hook: %s%s", f.name.c_str(), f.cls.c_str(), U(f.obj), Rva(vt),
            ok ? "" : "FAILED ", r.c_str());
    }
    LogLinks(players, fighters);
    if (first) {
        LogReflection();
        LogEffects();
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
            g_hookTracker.LogStatsAndReset();
            LogHistogram();
        }
        if (g_hookTracker.Frames(0) >= kHistFrames && !g_histOpen) LogHistogram();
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

    hook::SetCallback(&OnFighterEvent);
    if (HANDLE t = CreateThread(nullptr, 0, PollThread, nullptr, 0, nullptr)) CloseHandle(t);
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
