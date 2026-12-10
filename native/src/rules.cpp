#include "rules.h"

#include "track.h"

namespace ms::rules {

const std::vector<Rule>& All() {
    using track::BUTTON_2;
    using track::BUTTON_3;
    static const std::vector<Rule> kRules = {
        {"kazuya_pewgf", "Kazuya", "13f EWGF", "BP_Character_GRL_C", 1801, BUTTON_2, "R_Hand", true},
        {"devil_jin_pewgf", "Devil Jin", "13f EWGF", "BP_Character_SWL_C", 1791, BUTTON_2, "R_Hand", true},
        {"reina_pewgf", "Reina", "13f EWGF", "BP_Character_ZBR_C", 1845, BUTTON_2, "R_Hand", false},
        {"reina_pewgk", "Reina", "perfect EWGK", "BP_Character_ZBR_C", 1861, BUTTON_3, "L_Foot", false},
        {"heihachi_pewgf", "Heihachi", "13f EWGF", "BP_Character_BEE_C", 1776, BUTTON_2, "R_Hand", false},
        {"jin_pewgf", "Jin", "13f EWGF", "BP_Character_ANT_C", 1937, BUTTON_2, "R_Hand", false},
    };
    return kRules;
}

bool IsRuleMove(uint32_t move) {
    for (const Rule& r : All())
        if (r.move == move) return true;
    return false;
}

const Rule* Find(const std::string& cls, uint32_t move) {
    for (const Rule& r : All())
        if (r.move == move && cls == r.cls) return &r;
    return nullptr;
}

int Index(const Rule* r) { return static_cast<int>(r - All().data()); }

Decision Decide(const Rule& r, const uint32_t* newestFirst, int count) {
    Decision d;
    d.noInputData = count >= 3;
    for (int i = 0; i < count && d.noInputData; ++i) d.noInputData = newestFirst[i] == 0;
    if (!d.noInputData) {
        track::History h;
        for (int i = count - 1; i >= 0; --i) h.Push(newestFirst[i]);
        d.pressed = track::PerfectInput(h, r.button);
    }
    d.spark = d.noInputData || d.pressed;
    return d;
}

}  // namespace ms::rules
