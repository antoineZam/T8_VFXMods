// MishimaSparks: native TEKKEN 8 mod loaded by the Ultimate ASI Loader (dinput8.dll).
// Milestone 1: load, write our own log, and find the engine and the battle data (read only: no hook, no call
// into the game). What it finds is written to MishimaSparks.log for the next milestones.
#include <windows.h>

#include <string>
#include <vector>

#include "game.h"
#include "log.h"
#include "mem.h"
#include "ue.h"
#include "version.h"

using namespace ms;

namespace {

HMODULE g_self;
Module g_exe;

std::string Narrow(const std::wstring& w) {
    std::string s;
    for (wchar_t c : w) s.push_back(c < 128 ? static_cast<char>(c) : '?');
    return s;
}

unsigned long long Rva(uintptr_t a) { return g_exe.Contains(a) ? a - g_exe.base : 0; }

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
        GetCurrentProcessId(), static_cast<unsigned long long>(g_exe.base), static_cast<unsigned long long>(g_exe.size),
        g_exe.stamp, *game::BuildName(g_exe) ? game::BuildName(g_exe) : "unknown (not one this version was made on)");
    if (HMODULE loader = GetModuleHandleW(L"dinput8.dll"))
        Log("ASI_LOADER %s version %s", ModulePath(loader).c_str(), FileVersion(loader).c_str());
    else
        Log("ASI_LOADER dinput8.dll not loaded (this .asi was loaded by something else)");
    Log("SELF %s", ModulePath(g_self).c_str());
    HMODULE t8 = GetModuleHandleW(L"T8Mods.asi");
    if (!t8) t8 = GetModuleHandleW(L"dsound.dll");
    if (t8 && ModulePath(t8).find("T8Mods") != std::string::npos)
        Log("T8MODS loaded too (%s): this version only reads, nothing is shared with it", ModulePath(t8).c_str());
    else
        Log("T8MODS not loaded (yet)");
}

// Reflected functions and objects the next milestones use: spawn the effect, find the socket, play the sound.
const char* kFunctions[] = {
    "/Script/Niagara.NiagaraFunctionLibrary:SpawnSystemAttached",
    "/Script/Engine.SceneComponent:DoesSocketExist",
    "/Script/Engine.SceneComponent:SetRelativeScale3D",
    "/Script/Engine.Actor:K2_GetComponentsByClass",
    "/Script/AkAudio.AkGameplayStatics:PostEventByName",
    "/Script/AkAudio.AkGameplayStatics:PostEvent",
    "/Script/Engine.KismetSystemLibrary:MakeSoftObjectPath",
    "/Script/Engine.KismetSystemLibrary:Conv_SoftObjPathToSoftObjRef",
    "/Script/Engine.KismetSystemLibrary:LoadAsset_Blocking",
};
const char* kObjects[] = {
    "/Script/Niagara.Default__NiagaraFunctionLibrary",
    "/Script/AkAudio.Default__AkGameplayStatics",
    "/Script/Engine.Default__KismetSystemLibrary",
    "/Script/Engine.SkeletalMeshComponent",
};
const char* kEffects[] = {  // mishima-pewgf/mod/pewgf.json: blue, red, gold
    "/Game/Effect/Polariswork/Common/NiagaraSystem/ns_ef_cmnSpecialShot22.ns_ef_cmnSpecialShot22",
    "/Game/Effect/PolarisKGRwork/Common/NiagaraSystem/ns_ef_cmnSpecialShot22_Red.ns_ef_cmnSpecialShot22_Red",
    "/Game/Effect/PolarisV108Work/Common/NiagaraSystem/NS_EF_SpecialParticle03.NS_EF_SpecialParticle03",
};

void LogReflection() {
    std::vector<std::string> paths;
    for (const char* p : kFunctions) paths.push_back(p);
    for (const char* p : kObjects) paths.push_back(p);
    DWORD t0 = GetTickCount();
    std::vector<uintptr_t> found = ue::FindObjects(paths);
    Log("REFLECTION lookup of %zu objects took %lu ms over %d objects", paths.size(), GetTickCount() - t0,
        ue::NumObjects());
    size_t nf = sizeof kFunctions / sizeof *kFunctions;
    if (found[0] && !ue::E.fieldName) {
        std::string r;
        bool ok = ue::FindFieldLayout(found[0], "SystemTemplate", r);
        Log("FFIELD_LAYOUT %s %s", ok ? "found:" : "NOT FOUND:", r.c_str());
    }
    for (size_t i = 0; i < paths.size(); ++i) {
        uintptr_t o = found[i];
        if (!o) {
            Log("REFLECTION_MISSING %s", paths[i].c_str());
            continue;
        }
        if (i >= nf) {
            Log("REFLECTION_OBJECT %s = %#llx class %s", paths[i].c_str(), static_cast<unsigned long long>(o),
                ue::ClassName(o).c_str());
            continue;
        }
        Log("UFUNCTION %s = %#llx flags=%#x num_parms=%u parms_size=%#x return_offset=%#x native_rva=%#llx",
            paths[i].c_str(), static_cast<unsigned long long>(o), RdOr<uint32_t>(o + ue::kFuncFlags, 0),
            RdOr<uint8_t>(o + ue::kFuncNumParms, 0), RdOr<uint16_t>(o + ue::kFuncParmsSize, 0),
            RdOr<uint16_t>(o + ue::kFuncRetOffset, 0), Rva(RdOr<uintptr_t>(o + ue::kFuncNative, 0)));
        for (const ue::Param& p : ue::Params(o))
            Log("UFUNCTION_PARAM %s %s @%#x size %#x", p.name.c_str(), p.type.c_str(), p.offset, p.size);
    }
}

void LogEffects() {
    std::vector<std::string> paths(std::begin(kEffects), std::end(kEffects));
    std::vector<uintptr_t> found = ue::FindObjects(paths);
    for (size_t i = 0; i < paths.size(); ++i)
        Log("NIAGARA_SYSTEM %s %s", found[i] ? "loaded" : "not loaded", paths[i].c_str());
}

void LogFighterObjects(const uintptr_t players[2]) {
    int n = ue::NumObjects(), shown = 0;
    for (int i = 0; i < n && shown < 12; ++i) {
        uintptr_t o = ue::ObjectAt(i);
        if (!o) continue;
        std::string cls = ue::ClassName(o);
        if (cls.rfind("BP_Character_", 0) != 0) continue;
        std::string name = ue::ObjName(o);
        if (name.rfind("Default__", 0) == 0) continue;
        uintptr_t vt = RdOr<uintptr_t>(o, 0);
        Log("FIGHTER_OBJECT %s (%s) = %#llx index=%d is_player=%s vtable_rva=%#llx process_event_rva=%#llx",
            name.c_str(), cls.c_str(), static_cast<unsigned long long>(o), i,
            o == players[0] ? "P1" : o == players[1] ? "P2" : "no", Rva(vt),
            Rva(RdOr<uintptr_t>(vt + ue::E.peSlot * 8, 0)));
        ++shown;
    }
    if (!shown) Log("FIGHTER_OBJECT none with a BP_Character_ class");
}

void LogPlayers(const uintptr_t players[2], const game::Offsets& off) {
    for (int s = 0; s < 2; ++s) {
        uintptr_t p = players[s];
        uintptr_t vt = RdOr<uintptr_t>(p, 0);
        bool uobj = ue::IsLiveObject(p);
        Log("PLAYER P%d = %#llx move=%u frame=%u input=%#x move_frame=%u uobject=%s name=%s class=%s vtable_rva=%#llx", s + 1,
            static_cast<unsigned long long>(p), RdOr<uint32_t>(p + off.move, 0), RdOr<uint32_t>(p + off.frame, 0),
            RdOr<uint32_t>(p + off.input, 0), RdOr<uint32_t>(p + off.moveFrame, 0), uobj ? "yes" : "no",
            uobj ? ue::ObjName(p).c_str() : "-", uobj ? ue::ClassName(p).c_str() : "-", Rva(vt));
    }
}

void WatchMatches(uintptr_t rootStorage) {
    game::Offsets off;
    bool inMatch = false, reflected = false;
    for (;;) {
        uintptr_t players[2] = {};
        bool now = rootStorage && game::Players(rootStorage, off, players);
        if (now && !inMatch) {
            Log("MATCH_FOUND root=%#llx", static_cast<unsigned long long>(RdOr<uintptr_t>(rootStorage, 0)));
            Sleep(1000);  // let the fighters finish spawning
            if (game::Players(rootStorage, off, players)) {
                LogPlayers(players, off);
                LogFighterObjects(players);
                if (!reflected) LogReflection();
                reflected = true;
                LogEffects();
            }
        } else if (!now && inMatch) {
            Log("MATCH_LEFT");
        }
        inMatch = now;
        Sleep(250);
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
    uintptr_t rootStorage = game::FindRootStorage(g_exe, r);
    Log("BATTLE_ROOT %s", rootStorage ? r.c_str() : ("NOT FOUND: " + r).c_str());
    if (FARPROC post = GetProcAddress(GetModuleHandleW(nullptr),
                                      "?PostEvent@SoundEngine@AK@@YAIPEBD_KIP6AXW4AkCallbackType@@PEAUAkCallbackInfo@@@"
                                      "ZPEAXIPEAUAkExternalSourceInfo@@I@Z"))
        Log("WWISE_POSTEVENT exported by the exe at rva %#llx", Rva(reinterpret_cast<uintptr_t>(post)));
    else
        Log("WWISE_POSTEVENT not exported by this exe");
    if (!globals) {
        Log("ERROR engine globals not found: stopping");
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
    Log("UE_READY after %lu ms: %d objects, FUObjectItem size %#x, FName length shift %d, GUObjectArray rva %#llx, "
        "FNamePool rva %#llx",
        GetTickCount() - t0, ue::NumObjects(), ue::E.itemSize, ue::E.nameLenShift, Rva(ue::E.objects),
        Rva(ue::E.names));
    for (int i = 0; i < 3; ++i) {
        uintptr_t o = ue::ObjectAt(i);
        Log("UE_OBJECT %d = %s (class %s)", i, ue::PathName(o).c_str(), ue::ClassName(o).c_str());
    }
    bool pe = ue::FindProcessEvent(g_exe, r);
    Log("PROCESS_EVENT %s %s", pe ? "found:" : "NOT FOUND:", r.c_str());

    WatchMatches(rootStorage);
    return 0;
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = module;
        DisableThreadLibraryCalls(module);
        HMODULE pinned;  // never unloaded while our thread runs
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           reinterpret_cast<LPCWSTR>(&DllMain), &pinned);
        if (HANDLE t = CreateThread(nullptr, 0, MainThread, nullptr, 0, nullptr)) CloseHandle(t);
    }
    return TRUE;
}
