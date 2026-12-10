#pragma once
#include <cstdint>
#include <string>
#include <vector>

// The sparks: which fighter, which move, which button makes the perfect input, where the effect goes.
// Same sparks as mishima-pewgf/mod/pewgf.json (T8Mods rule keys, to compare with T8Mods.log).
namespace ms::rules {

struct Rule {
    const char* key;      // kazuya_pewgf, reina_pewgk...: T8Mods' rule and ini prefix
    const char* fighter;  // Kazuya
    const char* what;     // 13f EWGF
    const char* cls;      // BP_Character_GRL_C
    uint32_t move;        // the electric: the move the game lands on after a 1-frame move
    uint32_t button;      // input-word bit of the button: 2 = 0x8000, 3 = 0x1000
    const char* socket;   // R_Hand, L_Foot
    bool t8vfxHasIt;      // T8VFX's T8Mods shows its own spark there (Kazuya, Devil Jin)
};

const std::vector<Rule>& All();
bool IsRuleMove(uint32_t move);
const Rule* Find(const std::string& cls, uint32_t move);
int Index(const Rule* r);

// Spark or not when the rule's electric starts, from the side's input history (newest first): a perfect input with
// the rule's button, or no input data at all (3 frames or more, every word 0: the CPU / dummy side, where T8Mods
// plays the effect on every electric).
struct Decision {
    bool spark = false;
    bool noInputData = false;
    uint32_t pressed = 0;  // the button bit(s) of the perfect input
};
Decision Decide(const Rule& r, const uint32_t* newestFirst, int count);

}  // namespace ms::rules
