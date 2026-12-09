// When the effects appear after the electric starts (frame 0), for the move lasting `moveFrames` frames.
#include <cstdio>
#include <string>
#include <vector>

#include "../src/effects.h"
#include "../src/settings.h"

using namespace ms;

namespace {

std::vector<int> Frames(const settings::Spark& sp, int moveFrames) {
    std::vector<int> out;
    for (int d = 0; d < moveFrames; ++d) {
        effects::Step s = effects::Schedule(sp, d, static_cast<int>(out.size()));
        if (s == effects::Step::Stop) break;
        if (s == effects::Step::Spawn) out.push_back(d);
    }
    return out;
}

std::string Str(const std::vector<int>& v) {
    std::string s;
    for (int x : v) s += (s.empty() ? "" : ",") + std::to_string(x);
    return s.empty() ? "-" : s;
}

}  // namespace

int main() {
    settings::Spark def;  // mishima-pewgf's defaults: delay 1, every 3, 15 frames, max 20
    settings::Spark once = def;
    once.every = 0;
    settings::Spark untilEnd = def;
    untilEnd.untilEnd = true;
    settings::Spark max2 = def;
    max2.max = 2;
    settings::Spark delay0 = def;
    delay0.delay = 0;
    delay0.every = 2;
    delay0.duration = 6;
    struct Case {
        const char* what;
        const settings::Spark& sp;
        int moveFrames;
        const char* want;
    } cases[] = {
        {"defaults: 5 effects, as T8Mods.log (RULE_EFFECT every ~50 ms, 5 per spark)", def, 60, "1,4,7,10,13"},
        {"defaults, the move ends after 8 frames", def, 8, "1,4,7"},
        {"every = 0: once", once, 60, "1"},
        {"until the move ends (40 frames)", untilEnd, 40, "1,4,7,10,13,16,19,22,25,28,31,34,37"},
        {"max 2", max2, 60, "1,4"},
        {"delay 0, every 2, 6 frames", delay0, 60, "0,2,4"},
    };
    int fails = 0;
    for (const Case& c : cases) {
        std::string got = Str(Frames(c.sp, c.moveFrames));
        bool ok = got == c.want;
        printf("%s %s: %s%s\n", ok ? "ok  " : "FAIL", c.what, got.c_str(), ok ? "" : (std::string(" (want ") + c.want + ")").c_str());
        fails += !ok;
    }
    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails ? 1 : 0;
}
