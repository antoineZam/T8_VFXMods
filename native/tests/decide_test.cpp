// The spark decision on hand-written histories: EWGF / EWGK, perfect or not, CPU / dummy side (no input data).
#include <cstdio>
#include <string>
#include <vector>

#include "../src/rules.h"
#include "../src/track.h"

using namespace ms;

namespace {

constexpr uint32_t F = 0x8, N = 0x0, D = 0x2, DF = 0xA, B2 = 0x8000, B3 = 0x1000;

const rules::Rule& Rule(const char* key) {
    for (const rules::Rule& r : rules::All())
        if (std::string(r.key) == key) return r;
    static rules::Rule none{};
    return none;
}

}  // namespace

int main() {
    struct Case {
        const char* what;
        const char* rule;
        std::vector<uint32_t> h;  // newest first
        bool spark, noData;
    };
    const Case cases[] = {
        {"Kazuya perfect EWGF (1-frame move, then the electric)", "kazuya_pewgf", {DF | B2, DF | B2, N, F, F, F}, true, false},
        {"Reina EWGF with d", "reina_pewgf", {DF | B2, DF | B2, D, F, F}, true, false},
        {"slow EWGF: f, n, n, df+2", "reina_pewgf", {DF | B2, DF | B2, N, N, F, F}, false, false},
        {"slow EWGF: 2 one frame after df", "jin_pewgf", {DF | B2, DF, N, F, F}, false, false},
        {"EWGK rule, perfect df+3", "reina_pewgk", {DF | B3, DF | B3, N, F, F, F}, true, false},
        {"EWGK rule, a perfect df+2 does not count", "reina_pewgk", {DF | B2, DF | B2, N, F, F}, false, false},
        {"EWGF rule, a perfect df+3 does not count", "reina_pewgf", {DF | B3, DF | B3, N, F}, false, false},
        {"CPU / dummy: no input data", "devil_jin_pewgf", {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}, true, true},
        {"only 2 frames of history, all neutral: not enough to say", "heihachi_pewgf", {0, 0}, false, false},
        {"neutral now but inputs before: a human, not perfect", "kazuya_pewgf", {0, 0, 0, F, 0, 0}, false, false},
    };
    int fails = 0;
    for (const Case& c : cases) {
        rules::Decision d = rules::Decide(Rule(c.rule), c.h.data(), static_cast<int>(c.h.size()));
        bool ok = d.spark == c.spark && d.noInputData == c.noData;
        printf("%s %s -> %s%s\n", ok ? "ok  " : "FAIL", c.what, d.spark ? "spark" : "no spark",
               d.noInputData ? " (no input data)" : "");
        fails += !ok;
    }
    // T8VFX's T8Mods has its own spark for Kazuya and Devil Jin only: those two are left to it when it is loaded.
    std::string withT8vfx;
    for (const rules::Rule& r : rules::All())
        if (r.t8vfxHasIt) withT8vfx += std::string(withT8vfx.empty() ? "" : " ") + r.key;
    bool t8ok = withT8vfx == "kazuya_pewgf devil_jin_pewgf";
    printf("%s sparks T8VFX already has: %s\n", t8ok ? "ok  " : "FAIL", withT8vfx.c_str());
    fails += !t8ok;
    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails ? 1 : 0;
}
