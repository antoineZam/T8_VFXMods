#include "effects.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <vector>

#include "fighters.h"
#include "log.h"
#include "mem.h"
#include "rules.h"
#include "settings.h"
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
std::atomic<uintptr_t> g_system[settings::kColors];

// Game thread only.
struct Active {
    int rule = -1;
    uint32_t start = 0, move = 0;
    int spawned = 0;
    bool sounded = false;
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
    if (cache.tried[rule]) return cache.comp[rule];
    cache.tried[rule] = true;
    const rules::Rule& r = rules::All()[rule];
    if (!g_socketKnown[rule]) {
        Log("SPARK_SOCKET %s: the name %s is not in the game's name pool", r.key, r.socket);
        return 0;
    }
    for (uintptr_t mesh : c.meshes) {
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

uintptr_t Spawn(int side, int rule, const settings::Spark& sp, uint32_t at) {
    const rules::Rule& r = rules::All()[rule];
    uintptr_t system = g_system[sp.color];
    if (!system) {
        WarnOnce(1, "SPARK_EFFECT the %s effect is not loaded in the game (no effect)", settings::kColorNames[sp.color]);
        return 0;
    }
    uintptr_t mesh = SocketComponent(side, rule);
    if (!mesh) return 0;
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
    ++g_effects;
    Log("SPARK_EFFECT %s P%d component=%#llx socket=%s color=%s scale=%g at +%u", r.key, side + 1,
        static_cast<unsigned long long>(comp), r.socket, settings::kColorNames[sp.color], sp.scale, at);
    return comp;
}

void PlaySounds(int side, int rule, const settings::Settings& s) {
    const rules::Rule& r = rules::All()[rule];
    fighters::Components c;
    fighters::SideComponents(side, c);
    fighters::Actor actor;
    fighters::SideActor(side, actor);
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
    });
    g_spawn = f[0];
    g_socketExists = f[1];
    g_setScale = f[2];
    g_postByName = f[3];
    g_niagaraCdo = f[4];
    g_akCdo = f[5];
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
             "export %s; socket names:%s",
             spawnOk ? "ok" : "MISSING", socketOk ? "ok" : "MISSING", scaleOk ? "ok" : "missing (scale 1)",
             pbnOk ? "ok" : "missing", g_postEvent ? "ok" : "missing", sockets.c_str());
    report = b;
    bool ok = spawnOk && socketOk;
    g_ready = ok;
    return ok;
}

void ResolveSystems() {
    const settings::Settings& s = settings::Current();
    std::vector<std::string> paths(s.effect, s.effect + settings::kColors);
    std::vector<uintptr_t> found = ue::FindObjects(paths);
    for (int c = 0; c < settings::kColors; ++c) {
        uintptr_t prev = g_system[c].exchange(found[c]);
        if (found[c] && !(ue::ItemFlags(found[c]) & ue::kRootSet)) ue::AddToRoot(found[c]);
        if (found[c] != prev)
            Log("EFFECT %s = %s %s", settings::kColorNames[c], found[c] ? "loaded, kept loaded:" : "NOT LOADED:",
                paths[c].c_str());
    }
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
    g_active[side] = Active{rule, frame, move, 0, false};
}

void OnFrame(int side, uint32_t frame, uint32_t move) {
    Active& a = g_active[side];
    if (a.rule < 0) return;
    if (move != a.move || frame < a.start) {  // the move ended (or a new round)
        a.rule = -1;
        return;
    }
    const settings::Settings& s = settings::Current();
    const settings::Spark& sp = s.spark[a.rule];
    uint32_t d = frame - a.start;
    Step step = Schedule(sp, d, a.spawned);
    if (step == Step::Wait) return;
    if (step == Step::Stop || !s.enabled || !sp.on || g_disabled) {
        a.rule = -1;
        return;
    }
    if (!Spawn(side, a.rule, sp, d)) {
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

void LogStats() {
    Log("EFFECTS this match: %d effects, %d sounds, %d failed spawns%s", g_effects.exchange(0), g_sounds.exchange(0),
        g_failed.exchange(0), g_disabled ? " (effects disabled after a fault)" : "");
}

}  // namespace ms::effects
