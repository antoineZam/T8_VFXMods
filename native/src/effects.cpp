#include "effects.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <vector>

#include "fighters.h"
#include "log.h"
#include "mem.h"
#include "rules.h"
#include "settings.h"
#include "track.h"
#include "ue.h"

namespace ms::effects {

namespace {

constexpr int kMaxRules = 16, kParms = 0x100;

// Resolved once by Init (watch thread), published by g_ready.
uintptr_t g_niagaraCdo, g_akCdo, g_spawn, g_socketExists, g_setScale, g_postByName;
struct SpawnOffsets {
    int system, attach, name, locType, autoDestroy, autoActivate, pooling, preCull, ret;
} o_spawn;
int o_sockName, o_sockRet, o_scale, o_pbnName, o_pbnActor, o_pbnStop;
ue::FName g_socket[kMaxRules];
bool g_socketKnown[kMaxRules];
using PostEventFn = uint32_t (*)(const char* event, uint64_t gameObject, uint32_t flags, void* callback, void* cookie,
                                 uint32_t externals, void* externalSources, uint32_t playingId);
PostEventFn g_postEvent;
std::atomic<bool> g_ready{false}, g_disabled{false};
// Loading an effect that is not in memory: KismetSystemLibrary's MakeSoftObjectPath -> Conv_SoftObjPathToSoftObjRef
// -> LoadAsset_Blocking, on the game thread.
uintptr_t g_kslCdo, g_makePath, g_toSoftRef, g_loadAsset, g_niagaraSystemClass;
int o_mpString, o_mpRet, o_csPath, o_csRet, o_laAsset, o_laRet;
std::atomic<bool> g_canLoad{false};

// The colour parameters: NiagaraComponent's SetVariableLinearColor / SetVariableFloat, and each parameter's FName.
uintptr_t g_setColor, g_setFloat, g_setVec4;
int o_scName, o_scValue, o_sfName, o_sfValue, o_svName, o_svValue;
std::atomic<bool> g_resolveWanted{false};

// The colours' Niagara systems by path (watch thread finds, game thread loads and reads), the parameters' names.
std::mutex g_sysMu;
std::map<std::string, uintptr_t> g_systems;
std::map<std::string, ue::FName> g_paramNames;  // only the names found in the pool
std::deque<std::string> g_toLoad;   // paths the game thread loads, one per frame
std::set<std::string> g_loadFailed; // not tried again until the path changes in the ini

uintptr_t SystemFor(const std::string& path) {
    std::lock_guard<std::mutex> lock(g_sysMu);
    auto it = g_systems.find(path);
    return it == g_systems.end() ? 0 : it->second;
}

// Game thread only.
struct Active {
    int rule = -1;
    uint32_t start = 0, move = 0;
    int spawned = 0;
    bool sounded = false;
    int lastD = -1;  // the furthest frame after the start already handled (a rollback plays some again)
};
Active g_active[2];
struct SocketCache {
    uintptr_t actor = 0;
    uintptr_t comp[kMaxRules] = {};
    bool tried[kMaxRules] = {};
};
SocketCache g_cache[2];
bool g_warned[8];

std::atomic<int> g_effects{0}, g_sounds{0}, g_failed{0};

void WarnOnce(int which, const char* fmt, const char* arg) {
    if (g_warned[which]) return;
    g_warned[which] = true;
    Log(fmt, arg);
}

void Disable(const char* what) {
    if (!g_disabled.exchange(true))
        Log("EFFECTS_DISABLED a call to %s faulted (the game went on); no more effects until TEKKEN 8 restarts", what);
}

bool CallGame(uintptr_t obj, uintptr_t fn, void* parms, const char* what) {
    if (g_disabled) return false;
    if (ue::Call(obj, fn, parms)) return true;
    Disable(what);
    return false;
}

uint32_t PostEventSafe(const char* event, uint64_t gameObject) {
    __try {
        return g_postEvent(event, gameObject, 0, nullptr, nullptr, 0, nullptr, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// The skeletal mesh component of the side's actor that has the rule's socket (asked once per actor and rule).
uintptr_t SocketComponent(int side, int rule) {
    fighters::Components c;
    if (!fighters::SideComponents(side, c)) {
        WarnOnce(0, "SPARK_SOCKET %s: the fighter's components are not listed yet (no effect this time)", "");
        return 0;
    }
    SocketCache& cache = g_cache[side];
    if (cache.actor != c.actor) cache = SocketCache{c.actor};
    // Never call the game on an object that is gone (end of round, character change): the list is made again.
    if (!ue::IsLiveObject(c.actor)) {
        WarnOnce(3, "SPARK_SOCKET %s: the fighter's actor is gone (no effect this time)", "");
        return 0;
    }
    if (cache.tried[rule]) {
        if (!cache.comp[rule] || ue::IsLiveObject(cache.comp[rule])) return cache.comp[rule];
        Log("SPARK_SOCKET P%d: the mesh found earlier is gone, the fighter's components are listed again", side + 1);
        cache = SocketCache{c.actor};
        fighters::RescanComponents(side);
        return 0;
    }
    cache.tried[rule] = true;
    const rules::Rule& r = rules::All()[rule];
    if (!g_socketKnown[rule]) {
        Log("SPARK_SOCKET %s: the name %s is not in the game's name pool", r.key, r.socket);
        return 0;
    }
    for (uintptr_t mesh : c.meshes) {
        if (!ue::IsLiveObject(mesh)) continue;
        alignas(16) uint8_t p[kParms] = {};
        memcpy(p + o_sockName, &g_socket[rule], sizeof(ue::FName));
        if (!CallGame(mesh, g_socketExists, p, "DoesSocketExist")) return 0;
        if (p[o_sockRet]) {
            cache.comp[rule] = mesh;
            Log("SPARK_SOCKET %s P%d %s found on %s (%#llx)", r.key, side + 1, r.socket, ue::ObjName(mesh).c_str(),
                static_cast<unsigned long long>(mesh));
            return mesh;
        }
    }
    Log("SPARK_SOCKET %s P%d %s MISSING on the %zu skeletal meshes of the fighter", r.key, side + 1, r.socket,
        c.meshes.size());
    return 0;
}

uintptr_t Spawn(int side, int rule, const settings::Settings& s, const settings::Spark& sp, uint32_t at) {
    const rules::Rule& r = rules::All()[rule];
    const settings::Color& color = s.colors[sp.color];
    uintptr_t system = SystemFor(color.path);
    if (!system) {
        Log("SPARK_EFFECT %s P%d: the %s effect is not in memory (yet): no spark this time (%s)", r.key, side + 1,
            color.name.c_str(), color.path.c_str());
        return 0;
    }
    uintptr_t mesh = SocketComponent(side, rule);
    if (!mesh) return 0;
    if (!ue::IsLiveObject(system)) {
        Log("SPARK_EFFECT %s P%d: the %s effect is no longer in memory (no spark this time)", r.key, side + 1,
            color.name.c_str());
        return 0;
    }
    alignas(16) uint8_t p[kParms] = {};
    memcpy(p + o_spawn.system, &system, 8);
    memcpy(p + o_spawn.attach, &mesh, 8);
    memcpy(p + o_spawn.name, &g_socket[rule], sizeof(ue::FName));
    p[o_spawn.locType] = 0;  // EAttachLocation::KeepRelativeOffset; Location and Rotation 0: on the socket
    p[o_spawn.autoDestroy] = 1;
    p[o_spawn.autoActivate] = 1;
    p[o_spawn.pooling] = 0;  // ENCPoolMethod::None
    p[o_spawn.preCull] = 1;
    if (!CallGame(g_niagaraCdo, g_spawn, p, "SpawnSystemAttached")) return 0;
    uintptr_t comp;
    memcpy(&comp, p + o_spawn.ret, 8);
    if (!comp) {
        ++g_failed;
        Log("SPARK_EFFECT %s P%d: SpawnSystemAttached returned no component", r.key, side + 1);
        return 0;
    }
    if (sp.scale != 1.0f) {
        alignas(16) uint8_t q[kParms] = {};
        double v[3] = {sp.scale, sp.scale, sp.scale};
        memcpy(q + o_scale, v, sizeof v);
        CallGame(comp, g_setScale, q, "SetRelativeScale3D");
    }
    int set = 0;
    std::string missing;
    for (const settings::ColorParam& cp : color.params) {
        ue::FName fname;
        bool known;
        {
            std::lock_guard<std::mutex> lock(g_sysMu);
            auto it = g_paramNames.find(cp.name);
            known = it != g_paramNames.end();
            if (known) fname = it->second;
        }
        uintptr_t fn = cp.count == 1 ? g_setFloat : g_setColor;
        if (!known || !fn) {
            missing += " " + cp.name;
            continue;
        }
        alignas(16) uint8_t q[kParms] = {};
        memcpy(q + (cp.count == 1 ? o_sfName : o_scName), &fname, sizeof fname);
        memcpy(q + (cp.count == 1 ? o_sfValue : o_scValue), cp.value, cp.count == 1 ? 4 : 16);
        if (CallGame(comp, fn, q, cp.count == 1 ? "SetVariableFloat" : "SetVariableLinearColor")) ++set;
        if (cp.count == 4 && g_setVec4) {  // the same values for a parameter typed Vector4 rather than Color
            alignas(16) uint8_t w[kParms] = {};
            double v[4] = {cp.value[0], cp.value[1], cp.value[2], cp.value[3]};
            memcpy(w + o_svName, &fname, sizeof fname);
            memcpy(w + o_svValue, v, sizeof v);
            CallGame(comp, g_setVec4, w, "SetVariableVec4");
        }
    }
    ++g_effects;
    Log("SPARK_EFFECT %s P%d component=%#llx socket=%s color=%s scale=%g at +%u%s%s", r.key, side + 1,
        static_cast<unsigned long long>(comp), r.socket, color.name.c_str(), sp.scale, at,
        color.params.empty() ? "" : (" params set " + std::to_string(set) + "/" + std::to_string(color.params.size())).c_str(),
        missing.empty() ? "" : (", not set (name not in the game's name pool):" + missing).c_str());
    return comp;
}

// Game thread: LoadAsset_Blocking on a soft reference built from the path. 0 if it cannot be loaded.
uintptr_t LoadSystem(const std::string& path) {
    std::wstring w(path.begin(), path.end());
    struct FString {
        const wchar_t* data;
        int32_t num, max;
    } str{w.c_str(), static_cast<int32_t>(w.size() + 1), static_cast<int32_t>(w.size() + 1)};
    alignas(16) uint8_t a[kParms] = {}, b[kParms] = {}, c[kParms] = {};
    memcpy(a + o_mpString, &str, sizeof str);
    if (!CallGame(g_kslCdo, g_makePath, a, "MakeSoftObjectPath")) return 0;
    memcpy(b + o_csPath, a + o_mpRet, o_csRet - o_csPath);  // FSoftObjectPath, as the function returned it
    if (!CallGame(g_kslCdo, g_toSoftRef, b, "Conv_SoftObjPathToSoftObjRef")) return 0;
    memcpy(c + o_laAsset, b + o_csRet, o_laRet - o_laAsset);  // TSoftObjectPtr
    if (!CallGame(g_kslCdo, g_loadAsset, c, "LoadAsset_Blocking")) return 0;
    uintptr_t obj;
    memcpy(&obj, c + o_laRet, 8);
    return obj;
}

void PlaySounds(int side, int rule, const settings::Settings& s) {
    const rules::Rule& r = rules::All()[rule];
    fighters::Components c;
    fighters::SideComponents(side, c);
    fighters::Actor actor;
    fighters::SideActor(side, actor);
    if (c.ak && !ue::IsLiveObject(c.ak)) c.ak = 0;
    if (actor.obj && !ue::IsLiveObject(actor.obj)) actor.obj = 0;
    for (const std::string& ev : s.sounds) {
        uint32_t id = g_postEvent && c.ak ? PostEventSafe(ev.c_str(), static_cast<uint64_t>(c.ak)) : 0;
        if (id) {
            ++g_sounds;
            Log("SPARK_SOUND %s P%d %s playing_id=%u (AkComponent)", r.key, side + 1, ev.c_str(), id);
            continue;
        }
        if (!g_postByName || !g_akCdo || !actor.obj) {
            Log("SPARK_SOUND %s P%d %s: no way to post it", r.key, side + 1, ev.c_str());
            continue;
        }
        std::wstring w(ev.begin(), ev.end());
        struct FString {
            const wchar_t* data;
            int32_t num, max;
        } str{w.c_str(), static_cast<int32_t>(w.size() + 1), static_cast<int32_t>(w.size() + 1)};
        alignas(16) uint8_t p[kParms] = {};
        memcpy(p + o_pbnName, &str, sizeof str);
        memcpy(p + o_pbnActor, &actor.obj, 8);
        p[o_pbnStop] = 0;
        bool ok = CallGame(g_akCdo, g_postByName, p, "PostEventByName");
        if (ok) ++g_sounds;
        Log("SPARK_SOUND %s P%d %s %s (PostEventByName on the actor)", r.key, side + 1, ev.c_str(), ok ? "posted" : "FAILED");
    }
}

}  // namespace

bool Init(std::string& report) {
    std::vector<uintptr_t> f = ue::FindObjects({
        "/Script/Niagara.NiagaraFunctionLibrary:SpawnSystemAttached",
        "/Script/Engine.SceneComponent:DoesSocketExist",
        "/Script/Engine.SceneComponent:SetRelativeScale3D",
        "/Script/AkAudio.AkGameplayStatics:PostEventByName",
        "/Script/Niagara.Default__NiagaraFunctionLibrary",
        "/Script/AkAudio.Default__AkGameplayStatics",
        "/Script/Engine.KismetSystemLibrary:MakeSoftObjectPath",
        "/Script/Engine.KismetSystemLibrary:Conv_SoftObjPathToSoftObjRef",
        "/Script/Engine.KismetSystemLibrary:LoadAsset_Blocking",
        "/Script/Engine.Default__KismetSystemLibrary",
        "/Script/Niagara.NiagaraSystem",
        "/Script/Niagara.NiagaraComponent:SetVariableLinearColor",
        "/Script/Niagara.NiagaraComponent:SetVariableFloat",
        "/Script/Niagara.NiagaraComponent:SetVariableVec4",
    });
    g_spawn = f[0];
    g_socketExists = f[1];
    g_setScale = f[2];
    g_postByName = f[3];
    g_niagaraCdo = f[4];
    g_akCdo = f[5];
    g_makePath = f[6];
    g_toSoftRef = f[7];
    g_loadAsset = f[8];
    g_kslCdo = f[9];
    g_niagaraSystemClass = f[10];
    g_setColor = f[11];
    g_setFloat = f[12];
    g_setVec4 = f[13];
    if (!ue::E.fieldName) {
        report = "the FField layout is not known yet (parameters cannot be read)";
        return false;
    }
    o_spawn = {ue::ParamOffset(g_spawn, "SystemTemplate"), ue::ParamOffset(g_spawn, "AttachToComponent"),
               ue::ParamOffset(g_spawn, "AttachPointName"),   ue::ParamOffset(g_spawn, "LocationType"),
               ue::ParamOffset(g_spawn, "bAutoDestroy"),      ue::ParamOffset(g_spawn, "bAutoActivate"),
               ue::ParamOffset(g_spawn, "PoolingMethod"),     ue::ParamOffset(g_spawn, "bPreCullCheck"),
               ue::ParamOffset(g_spawn, "ReturnValue")};
    o_sockName = ue::ParamOffset(g_socketExists, "InSocketName");
    o_sockRet = ue::ParamOffset(g_socketExists, "ReturnValue");
    o_scale = ue::ParamOffset(g_setScale, "NewScale3D");
    o_pbnName = ue::ParamOffset(g_postByName, "EventName");
    o_pbnActor = ue::ParamOffset(g_postByName, "Actor");
    o_pbnStop = ue::ParamOffset(g_postByName, "bStopWhenAttachedToDestroyed");
    const int* so = &o_spawn.system;
    bool spawnOk = g_spawn && g_niagaraCdo;
    for (int i = 0; i < 9; ++i) spawnOk &= so[i] >= 0 && so[i] < kParms - 8;
    bool socketOk = g_socketExists && o_sockName >= 0 && o_sockRet >= 0;
    bool scaleOk = g_setScale && o_scale >= 0;
    if (!scaleOk) g_setScale = 0;
    bool pbnOk = g_postByName && g_akCdo && o_pbnName >= 0 && o_pbnActor >= 0 && o_pbnStop >= 0;
    if (!pbnOk) g_postByName = 0;
    o_mpString = ue::ParamOffset(g_makePath, "PathString");
    o_mpRet = ue::ParamOffset(g_makePath, "ReturnValue");
    o_csPath = ue::ParamOffset(g_toSoftRef, "SoftObjectPath");
    o_csRet = ue::ParamOffset(g_toSoftRef, "ReturnValue");
    o_laAsset = ue::ParamOffset(g_loadAsset, "Asset");
    o_laRet = ue::ParamOffset(g_loadAsset, "ReturnValue");
    // FSoftObjectPath and TSoftObjectPtr are copied from one call's return value to the next call's parameter.
    int pathSize = o_csRet - o_csPath, refSize = o_laRet - o_laAsset;
    bool loadOk = g_kslCdo && g_makePath && g_toSoftRef && g_loadAsset && g_niagaraSystemClass && o_mpString >= 0 &&
                  o_mpRet >= 0 && o_csPath >= 0 && o_laAsset >= 0 && pathSize > 0 && pathSize <= 0x40 && refSize > 0 &&
                  refSize <= 0x60 && o_mpRet + pathSize <= kParms && o_csRet + refSize <= kParms && o_laRet + 8 <= kParms;
    g_canLoad = loadOk;
    o_scName = ue::ParamOffset(g_setColor, "InVariableName");
    o_scValue = ue::ParamOffset(g_setColor, "InValue");
    o_sfName = ue::ParamOffset(g_setFloat, "InVariableName");
    o_sfValue = ue::ParamOffset(g_setFloat, "InValue");
    if (o_scName < 0 || o_scValue < 0 || o_scValue + 16 > kParms) g_setColor = 0;
    if (o_sfName < 0 || o_sfValue < 0 || o_sfValue + 4 > kParms) g_setFloat = 0;
    o_svName = ue::ParamOffset(g_setVec4, "InVariableName");
    o_svValue = ue::ParamOffset(g_setVec4, "InValue");
    int vecSize = 0;
    for (const ue::Param& p : ue::Params(g_setVec4))
        if (p.name == "InValue") vecSize = p.size;
    if (o_svName < 0 || o_svValue < 0 || vecSize != 32 || o_svValue + 32 > kParms) g_setVec4 = 0;  // FVector4: 4 doubles

    std::string sockets;
    const auto& all = rules::All();
    for (size_t i = 0; i < all.size() && i < kMaxRules; ++i) {
        g_socketKnown[i] = ue::FindName(all[i].socket, g_socket[i]);
        if (sockets.find(all[i].socket) == std::string::npos)
            sockets += std::string(" ") + all[i].socket + (g_socketKnown[i] ? "" : "(MISSING)");
    }
    g_postEvent = reinterpret_cast<PostEventFn>(GetProcAddress(
        GetModuleHandleW(nullptr),
        "?PostEvent@SoundEngine@AK@@YAIPEBD_KIP6AXW4AkCallbackType@@PEAUAkCallbackInfo@@@ZPEAXIPEAUAkExternalSourceInfo@@I@Z"));
    char b[400];
    snprintf(b, sizeof b,
             "SpawnSystemAttached %s, DoesSocketExist %s, SetRelativeScale3D %s, PostEventByName %s, Wwise PostEvent "
             "export %s, effect loading %s, colour parameters %s; socket names:%s",
             spawnOk ? "ok" : "MISSING", socketOk ? "ok" : "MISSING", scaleOk ? "ok" : "missing (scale 1)",
             pbnOk ? "ok" : "missing", g_postEvent ? "ok" : "missing", loadOk ? "ok" : "missing (in-memory effects only)",
             g_setColor && g_setFloat ? "ok" : "MISSING", sockets.c_str());
    report = b;
    bool ok = spawnOk && socketOk;
    g_ready = ok;
    return ok;
}

void ResolveSystems() {
    const settings::Settings& s = settings::Current();
    std::vector<std::string> paths;
    for (const settings::Color& c : s.colors) paths.push_back(c.path);
    std::vector<uintptr_t> found = ue::FindObjects(paths);
    std::vector<bool> used(paths.size(), false);  // only the colours a spark that is on uses get loaded
    for (const settings::Spark& sp : s.spark)
        if (s.enabled && sp.on) used[sp.color] = true;
    // The colour parameters' names: in the name pool once their effect is in memory (read here, slow, not on the game
    // thread; asked again after a load).
    std::vector<std::string> wanted;
    {
        std::lock_guard<std::mutex> lock(g_sysMu);
        for (size_t i = 0; i < paths.size(); ++i)
            if (used[i])
                for (const settings::ColorParam& cp : s.colors[i].params)
                    if (!g_paramNames.count(cp.name)) wanted.push_back(cp.name);
    }
    for (const std::string& n : wanted) {
        ue::FName fname;
        bool ok = ue::FindName(n.c_str(), fname);
        std::lock_guard<std::mutex> lock(g_sysMu);
        if (ok) g_paramNames[n] = fname;
        Log("EFFECT_PARAMETER %s %s", n.c_str(), ok ? "found" : "not in the name pool yet (its effect is not loaded)");
    }
    std::lock_guard<std::mutex> lock(g_sysMu);
    for (size_t i = 0; i < paths.size(); ++i) {
        const std::string& name = s.colors[i].name;
        if (!found[i] && !used[i]) continue;
        uintptr_t& known = g_systems[paths[i]];
        if (found[i]) {
            if (!(ue::ItemFlags(found[i]) & ue::kRootSet)) ue::AddToRoot(found[i]);
            if (known != found[i]) Log("EFFECT %s = in memory, kept loaded: %s", name.c_str(), paths[i].c_str());
            known = found[i];
        } else if (!ue::IsLiveObject(known)) {
            known = 0;
            bool queued = false;
            for (const std::string& q : g_toLoad) queued |= q == paths[i];
            if (g_loadFailed.count(paths[i])) {
                Log("EFFECT %s = could not be loaded earlier, not tried again: %s", name.c_str(), paths[i].c_str());
            } else if (!queued && g_canLoad) {
                g_toLoad.push_back(paths[i]);
                Log("EFFECT %s = not in memory: the game loads it at the next frame: %s", name.c_str(), paths[i].c_str());
            } else if (!g_canLoad) {
                Log("EFFECT %s = NOT IN MEMORY and no way to load it: %s", name.c_str(), paths[i].c_str());
            }
        }
    }
}

void GameTick() {
    if (!g_canLoad || g_disabled) return;
    std::string path;
    {
        std::lock_guard<std::mutex> lock(g_sysMu);
        if (g_toLoad.empty()) return;
        path = g_toLoad.front();
        g_toLoad.pop_front();
    }
    ULONGLONG t0 = GetTickCount64();
    uintptr_t obj = LoadSystem(path);
    bool ok = obj && ue::IsLiveObject(obj) && ue::IsA(obj, g_niagaraSystemClass);
    if (ok && !(ue::ItemFlags(obj) & ue::kRootSet)) ue::AddToRoot(obj);
    {
        std::lock_guard<std::mutex> lock(g_sysMu);
        if (ok)
            g_systems[path] = obj;
        else
            g_loadFailed.insert(path);
    }
    if (ok) {
        Log("EFFECT_LOADED in %llu ms, kept loaded: %s", static_cast<unsigned long long>(GetTickCount64() - t0),
            path.c_str());
        g_resolveWanted = true;  // its parameters' names are in the pool now
    }
    else
        Log("EFFECT_LOAD_FAILED %s: %s", obj ? "not a Niagara system" : "the game found no such asset", path.c_str());
}

void OnSpark(int side, int rule, uint32_t frame, uint32_t move) {
    const settings::Settings& s = settings::Current();
    const rules::Rule& r = rules::All()[rule];
    if (!s.enabled || !s.spark[rule].on) {
        Log("SPARK_OFF %s P%d (switched off in MishimaSparks.ini)", r.key, side + 1);
        return;
    }
    if (!g_ready || g_disabled) {
        WarnOnce(2, "SPARK %s: effects are not available (see EFFECTS_INIT / EFFECTS_DISABLED)", r.key);
        return;
    }
    g_active[side] = Active{rule, frame, move, 0, false, -1};
}

void OnFrame(int side, uint32_t frame, uint32_t move) {
    Active& a = g_active[side];
    if (a.rule < 0) return;
    if (frame < a.start) {  // a rollback to before the electric: the game plays it again (decided once)
        if (a.start - frame > track::kMaxRollback || frame <= 1) a.rule = -1;  // far back or frame 1: a new round
        return;
    }
    if (move != a.move) {  // the move ended
        a.rule = -1;
        return;
    }
    const settings::Settings& s = settings::Current();
    const settings::Spark& sp = s.spark[a.rule];
    uint32_t d = frame - a.start;
    if (static_cast<int>(d) <= a.lastD) return;  // played again after a rollback: its effect is already there
    a.lastD = static_cast<int>(d);
    Step step = Schedule(sp, d, a.spawned);
    if (step == Step::Wait) return;
    if (step == Step::Stop || !s.enabled || !sp.on || g_disabled) {
        a.rule = -1;
        return;
    }
    if (!Spawn(side, a.rule, s, sp, d)) {
        a.rule = -1;
        return;
    }
    ++a.spawned;
    if (!a.sounded) {
        a.sounded = true;
        PlaySounds(side, a.rule, s);
    }
}

Step Schedule(const settings::Spark& sp, uint32_t d, int spawned) {
    if (d < static_cast<uint32_t>(sp.delay)) return Step::Wait;
    uint32_t k = d - sp.delay;
    if ((!sp.untilEnd && k >= static_cast<uint32_t>(sp.duration)) || spawned >= sp.max || (sp.every == 0 && k > 0))
        return Step::Stop;
    if (sp.every > 0 && k % sp.every) return Step::Wait;
    return Step::Spawn;
}

bool TakeResolveRequest() { return g_resolveWanted.exchange(false); }

void Cancel(int side) { g_active[side].rule = -1; }

void LogStats() {
    Log("EFFECTS this match: %d effects, %d sounds, %d failed spawns%s", g_effects.exchange(0), g_sounds.exchange(0),
        g_failed.exchange(0), g_disabled ? " (effects disabled after a fault)" : "");
}

}  // namespace ms::effects
