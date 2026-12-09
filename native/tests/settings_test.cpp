// MishimaSparks.ini: written with the defaults when missing, read back, values clamped, re-read after a change.
#include <windows.h>

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "../src/rules.h"
#include "../src/settings.h"

using namespace ms;

namespace {

int g_fails = 0;
void Check(bool ok, const char* what) {
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    g_fails += !ok;
}

int RuleIndex(const char* key) {
    const auto& all = rules::All();
    for (size_t i = 0; i < all.size(); ++i)
        if (std::string(all[i].key) == key) return static_cast<int>(i);
    return -1;
}

std::string ReadAll(const std::wstring& path) {
    std::ifstream f(path, std::ios::binary);
    std::ostringstream o;
    o << f.rdbuf();
    return o.str();
}

}  // namespace

int main() {
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    std::wstring path = std::wstring(tmp) + L"MishimaSparks_settings_test.ini";
    DeleteFileW(path.c_str());

    std::string r;
    settings::Load(path, r);
    printf("load: %s\n", r.c_str());
    const settings::Settings& d = settings::Current();
    std::string text = ReadAll(path);
    Check(GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES, "missing ini written");
    Check(text.find("\r\n") != std::string::npos, "written with CRLF line ends");
    Check(text.find("kazuya_pewgf = 1") != std::string::npos && text.find("reina_pewgk_color = blue") != std::string::npos,
          "every spark has its keys");
    Check(d.enabled && d.spark.size() == rules::All().size(), "defaults: on, one entry per spark");
    int dj = RuleIndex("devil_jin_pewgf"), kz = RuleIndex("kazuya_pewgf"), gk = RuleIndex("reina_pewgk");
    Check(d.spark[dj].color == settings::kRed && d.spark[kz].color == settings::kBlue, "Devil Jin red, Kazuya blue");
    const settings::Spark& k = d.spark[kz];
    Check(k.on && k.scale == 1.5f && k.delay == 1 && !k.untilEnd && k.duration == 15 && k.every == 3 && k.max == 20,
          "Kazuya: 1.5, delay 1, 15 frames, every 3, max 20 (as mishima-pewgf)");
    Check(d.sounds.size() == 2 && d.sounds[0] == "Play_SE_Just", "sound Play_SE_Just twice");
    Check(d.colors.size() == settings::kBuiltInColors &&
              d.colors[settings::kGold].path.find("NS_EF_SpecialParticle03") != std::string::npos &&
              d.colors[settings::kPurple].name == "purple" &&
              d.colors[settings::kPurple].path.find("NS_EF_Zbr_HandLightning01") != std::string::npos &&
              d.colors[settings::kBlack].path.find("NS_EF_Zbr_lightnig01") != std::string::npos,
          "built-in colours: blue, red, gold, purple (Reina's hand lightning), black (her black lightning)");
    Check(text.find("effect_purple = /Game/") != std::string::npos, "the ini lists every colour's effect");

    Sleep(20);  // a later write time
    {
        std::ofstream f(path, std::ios::binary | std::ios::app);
        f << "\r\nkazuya_pewgf = 0\r\nreina_pewgk_color = GOLD ; comment\r\njin_pewgf_scale = 9\r\nheihachi_pewgf_every = 1\r\n"
             "reina_pewgf_max = 0\r\nreina_pewgf_until_end = 1\r\nsound = Play_SE_Just\r\nlog_moves = 1\r\n"
             "devil_jin_pewgf_color = pink\r\n";
    }
    bool reloaded = settings::ReloadIfChanged(r);
    printf("reload: %s\n", r.c_str());
    const settings::Settings& s = settings::Current();
    Check(reloaded, "change seen and re-read");
    Check(!s.spark[kz].on, "kazuya_pewgf = 0 switches it off");
    Check(s.spark[gk].color == settings::kGold, "colour name case-insensitive, comment ignored");
    Check(s.spark[RuleIndex("jin_pewgf")].scale == 3.0f, "scale 9 clamped to 3");
    Check(s.spark[RuleIndex("heihachi_pewgf")].every == 2, "every 1 becomes 2");
    Check(s.spark[RuleIndex("reina_pewgf")].max == 1 && s.spark[RuleIndex("reina_pewgf")].untilEnd, "max 0 clamped to 1, until_end");
    Check(s.sounds.size() == 1 && s.logMoves, "sound list and log_moves");
    Check(s.spark[dj].color == settings::kRed &&
              r.find("devil_jin_pewgf_color = pink: unknown colour (blue, red, gold, purple, black), red kept") !=
                  std::string::npos,
          "unknown colour refused and reported with the colours there are");
    Check(r.find("jin_pewgf_scale = 9: outside 0.5-3, 3 used") != std::string::npos, "clamping reported");
    Check(&d != &s && d.spark[kz].on, "the previous settings stay valid (a reload publishes a new copy)");
    Check(!settings::ReloadIfChanged(r), "no change: not re-read");

    // A value that cannot be used keeps the one in force (here gold, set above), not the default (blue).
    Sleep(20);
    {
        std::ofstream f(path, std::ios::binary | std::ios::app);
        f << "reina_pewgk_color = violet\r\nkazuya_pewgf_delay = abc\r\nreina_pewgf_scale = 2.5\r\n";
    }
    settings::ReloadIfChanged(r);
    printf("reload: %s\n", r.c_str());
    const settings::Settings& t = settings::Current();
    Check(t.spark[gk].color == settings::kGold && r.find("reina_pewgk_color = violet: unknown colour") != std::string::npos &&
              r.find("gold kept") != std::string::npos,
          "unknown colour keeps the colour in force (gold), not the default (blue)");
    Check(t.spark[kz].delay == 1 && r.find("kazuya_pewgf_delay = abc: not a number, 1 kept") != std::string::npos,
          "a value that is not a number keeps the value in force");
    Check(t.spark[RuleIndex("reina_pewgf")].scale == 2.5f, "a valid change next to them still applies");

    // Built-in purple / black, and colours of one's own: effect_<name> = <path>.
    Sleep(20);
    {
        std::ofstream f(path, std::ios::binary | std::ios::app);
        f << "reina_pewgk_color = purple\r\nkazuya_pewgf_color = Black\r\n"
             "effect_violet = /Game/Effect/Polariswork/Character/zbr/NiagaraSystem/NS_EF_Zbr_Thunder02.NS_EF_Zbr_Thunder02\r\n"
             "jin_pewgf_color = violet\r\neffect_blue = /Game/Custom/NS_Blue.NS_Blue\r\n"
             "effect_Bad Name = /Game/X.X\r\neffect_nopath = here\r\n";
    }
    settings::ReloadIfChanged(r);
    printf("reload: %s\n", r.c_str());
    const settings::Settings& u = settings::Current();
    int violet = u.ColorIndex("violet");
    Check(u.spark[gk].color == settings::kPurple && u.spark[kz].color == settings::kBlack, "purple and black (any case)");
    Check(violet == settings::kBuiltInColors && u.spark[RuleIndex("jin_pewgf")].color == violet &&
              u.colors[violet].path.find("NS_EF_Zbr_Thunder02") != std::string::npos,
          "effect_violet adds the colour violet, usable at once");
    Check(u.colors[settings::kBlue].path == "/Game/Custom/NS_Blue.NS_Blue", "effect_blue changes the blue effect");
    Check(u.ColorIndex("nopath") < 0 && r.find("effect_nopath = here: a colour needs") != std::string::npos,
          "a colour without an effect path is refused and reported");
    Check(r.find("colours blue, red, gold, purple, black, violet") != std::string::npos, "the log lists the colours");
    DeleteFileW(path.c_str());
    printf("%s\n", g_fails ? "FAILED" : "all ok");
    return g_fails ? 1 : 0;
}
