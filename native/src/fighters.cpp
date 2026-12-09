#include "fighters.h"

#include <atomic>
#include <cstdio>
#include <map>
#include <mutex>

#include "log.h"
#include "mem.h"
#include "ue.h"

namespace ms::fighters {

namespace {

std::mutex g_mu;  // g_present, g_side, g_known
std::vector<Actor> g_present;
Actor g_side[2];
bool g_known = false;

// OnPlayerMotionShift votes: game thread only (forgotten at its next use after Reset).
struct Vote {
    uintptr_t actor;
    uint32_t v[2];
    uint32_t shifts;
};
constexpr int kVotes = 8;
Vote g_votes[kVotes];
int g_nVotes = 0;
uint32_t g_lastChange[2];
bool g_hasChange[2];
std::atomic<bool> g_votesReset{true};

void ForgetVotesIfAsked() {
    if (!g_votesReset.exchange(false)) return;
    g_nVotes = 0;
    g_hasChange[0] = g_hasChange[1] = false;
}

bool Find(const std::vector<Actor>& list, uintptr_t obj, Actor& out) {
    for (const Actor& a : list)
        if (a.obj == obj) {
            out = a;
            return true;
        }
    return false;
}

std::vector<Actor> Present() {
    std::lock_guard<std::mutex> lock(g_mu);
    return g_present;
}

void SetSides(const Actor& p1, const Actor& p2, const std::string& how) {
    std::lock_guard<std::mutex> lock(g_mu);
    if (g_known) return;
    g_side[0] = p1;
    g_side[1] = p2;
    g_known = true;
    Log("SIDES P1 = %s (%s), P2 = %s (%s), from %s", p1.name.c_str(), p1.cls.c_str(), p2.name.c_str(), p2.cls.c_str(),
        how.c_str());
}

// Game thread: a clear winner on each side, different actors -> the sides.
void CheckVotes() {
    if (Resolved() || g_nVotes < 2) return;
    int best[2];
    for (int s = 0; s < 2; ++s) {
        best[s] = 0;
        for (int i = 1; i < g_nVotes; ++i)
            if (g_votes[i].v[s] > g_votes[best[s]].v[s]) best[s] = i;
        uint32_t mine = g_votes[best[s]].v[s], other = g_votes[best[s]].v[1 - s], second = 0;
        for (int i = 0; i < g_nVotes; ++i)
            if (i != best[s] && g_votes[i].v[s] > second) second = g_votes[i].v[s];
        if (mine < 6 || other * 3 > mine || second * 3 > mine) return;
    }
    if (best[0] == best[1]) return;
    std::vector<Actor> present = Present();
    Actor a[2];
    if (!Find(present, g_votes[best[0]].actor, a[0]) || !Find(present, g_votes[best[1]].actor, a[1])) return;
    char how[160];
    snprintf(how, sizeof how, "OnPlayerMotionShift votes (P1 %u vs %u, P2 %u vs %u)", g_votes[best[0]].v[0],
             g_votes[best[0]].v[1], g_votes[best[1]].v[1], g_votes[best[1]].v[0]);
    SetSides(a[0], a[1], how);
}

const char* kScalarTypes[] = {"IntProperty",  "ByteProperty",   "BoolProperty",   "EnumProperty",  "UInt32Property",
                              "Int8Property", "Int16Property",  "UInt16Property", "FloatProperty"};

// "+0x90" / "-0x90"
std::string SignedHex(long long v) {
    char b[32];
    snprintf(b, sizeof b, "%c%#llx", v < 0 ? '-' : '+', static_cast<unsigned long long>(v < 0 ? -v : v));
    return b;
}

bool IsScalar(const std::string& type) {
    for (const char* t : kScalarTypes)
        if (type == t) return true;
    return false;
}

}  // namespace

std::vector<Actor> FindActors() {
    std::vector<Actor> out;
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

void Reset(const std::vector<Actor>& present) {
    std::lock_guard<std::mutex> lock(g_mu);
    g_present = present;
    g_known = false;
    g_votesReset = true;
}

bool SideActor(int side, Actor& out) {
    std::lock_guard<std::mutex> lock(g_mu);
    if (!g_known) return false;
    out = g_side[side];
    return true;
}

bool Resolved() {
    std::lock_guard<std::mutex> lock(g_mu);
    return g_known;
}

std::vector<std::string> PresentClasses() {
    std::vector<std::string> out;
    for (const Actor& a : Present()) out.push_back(a.cls);
    return out;
}

void MapByPlayerRefs(const uintptr_t players[2]) {
    const size_t kBack = 0x200, kSize = 0x6200;
    std::vector<Actor> present = Present();
    std::map<uintptr_t, size_t> found[2];  // fighter actor -> first offset that leads to it
    for (int s = 0; s < 2; ++s) {
        int logged = 0;
        for (auto& [off, v] : Qwords(players[s] - kBack, kSize)) {
            if (!Plausible(v) || (v & 7) || !ue::IsLiveObject(v)) continue;
            Actor actor;
            bool isFighter = false;
            uintptr_t o = v;
            for (int k = 0; o && k < 8 && !isFighter; ++k, o = RdOr<uintptr_t>(o + ue::kObjOuter, 0))
                isFighter = Find(present, o, actor);
            long long rel = static_cast<long long>(off) - static_cast<long long>(kBack);
            if (logged++ < 20)
                Log("PLAYER_REF P%d%s -> %s %s%s%s", s + 1, SignedHex(rel).c_str(), ue::ClassName(v).c_str(), ue::ObjName(v).c_str(),
                    isFighter ? " -> fighter " : "", isFighter ? actor.name.c_str() : "");
            if (isFighter && !found[s].count(actor.obj)) found[s][actor.obj] = off;
        }
        if (!logged) Log("PLAYER_REF P%d: no Unreal object in [%#zx before, %#zx after]", s + 1, kBack, kSize - kBack);
    }
    if (found[0].size() == 1 && found[1].size() == 1 && found[0].begin()->first != found[1].begin()->first) {
        Actor a[2];
        Find(present, found[0].begin()->first, a[0]);
        Find(present, found[1].begin()->first, a[1]);
        char how[160];
        snprintf(how, sizeof how, "the player structs (P1%s, P2%s)",
                 SignedHex(static_cast<long long>(found[0].begin()->second) - static_cast<long long>(kBack)).c_str(),
                 SignedHex(static_cast<long long>(found[1].begin()->second) - static_cast<long long>(kBack)).c_str());
        SetSides(a[0], a[1], how);
    } else {
        Log("SIDES not found from the player structs (fighters reached: P1 %zu, P2 %zu)", found[0].size(),
            found[1].size());
    }
}

void NoteMoveChange(int side, uint32_t frame) {
    ForgetVotesIfAsked();
    g_lastChange[side] = frame;
    g_hasChange[side] = true;
}

void NoteMotionShift(uintptr_t actor, const uint32_t sideFrames[2]) {
    ForgetVotesIfAsked();
    Vote* v = nullptr;
    for (int i = 0; i < g_nVotes && !v; ++i)
        if (g_votes[i].actor == actor) v = &g_votes[i];
    if (!v) {
        if (g_nVotes >= kVotes) return;
        v = &g_votes[g_nVotes++];
        *v = {actor, {0, 0}, 0};
    }
    ++v->shifts;
    for (int s = 0; s < 2; ++s)
        if (g_hasChange[s] && sideFrames[s] >= g_lastChange[s] && sideFrames[s] - g_lastChange[s] <= 1) ++v->v[s];
    CheckVotes();
}

void LogVotes() {
    std::vector<Actor> present = Present();
    int n = g_nVotes;
    if (!n) Log("MOTION_SHIFT_VOTES none (no OnPlayerMotionShift on the fighters)");
    for (int i = 0; i < n; ++i) {
        Actor a;
        bool known = Find(present, g_votes[i].actor, a);
        Log("MOTION_SHIFT_VOTES %s: %u calls, after a P1 move change %u, after a P2 move change %u",
            known ? a.name.c_str() : "?", g_votes[i].shifts, g_votes[i].v[0], g_votes[i].v[1]);
    }
}

void LogRootRefs(uintptr_t root) {
    int logged = 0;
    for (auto& [off, v] : Qwords(root, 0x1000)) {
        if (!Plausible(v) || (v & 7) || !ue::IsLiveObject(v)) continue;
        if (logged++ >= 16) break;
        Log("ROOT_REF +%#zx -> %s %s", off, ue::ClassName(v).c_str(), ue::ObjName(v).c_str());
    }
    if (!logged) Log("ROOT_REF no Unreal object in the battle root's first 0x1000 bytes");
}

void LogActorProperties(const std::vector<Actor>& actors) {
    const char* classes[] = {"/Script/Polaris.PolarisCharacterActor",
                             "/Game/Character/Blueprints/BP_PolarisCharacterActorBase.BP_PolarisCharacterActorBase_C"};
    for (const char* path : classes) {
        uintptr_t cls = ue::FindObjects({path})[0];
        if (!cls) {
            Log("CLASS_PROPS %s not found", path);
            continue;
        }
        std::vector<ue::Param> props = ue::Params(cls);
        Log("CLASS_PROPS %s: %zu properties", path, props.size());
        std::string line;
        for (size_t i = 0; i < props.size(); ++i) {
            char item[160];
            snprintf(item, sizeof item, "%s%s:%s@%#x", line.empty() ? "" : " ", props[i].name.c_str(),
                     props[i].type.c_str(), props[i].offset);
            line += item;
            if (i % 8 == 7 || i + 1 == props.size()) {
                Log("CLASS_PROPS   %s", line.c_str());
                line.clear();
            }
        }
        for (const ue::Param& p : props) {
            if (!IsScalar(p.type) || (p.size != 1 && p.size != 2 && p.size != 4)) continue;
            std::string values;
            bool differ = false;
            uint32_t first = 0;
            for (size_t k = 0; k < actors.size(); ++k) {
                uint32_t v = 0;
                SafeCopy(&v, actors[k].obj + p.offset, p.size);
                if (k == 0) first = v;
                differ |= v != first;
                char item[96];
                snprintf(item, sizeof item, "%s%s=%#x", k ? " " : "", actors[k].name.c_str(), v);
                values += item;
            }
            if (differ) Log("ACTOR_PROP %s %s @%#x differs: %s", p.name.c_str(), p.type.c_str(), p.offset, values.c_str());
        }
    }
}

}  // namespace ms::fighters
