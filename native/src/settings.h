#pragma once
#include <string>
#include <vector>

// MishimaSparks.ini, next to the .asi: one switch and the look of each spark (same keys as mishima-pewgf's
// T8Mods.ini), the colours (each one a Niagara system of the game), the sound. Written with the defaults when
// missing; re-read when saved.
namespace ms::settings {

// The colours every install has: the game's three spark effects (more can come from effect_<name> keys, not in the
// default ini). Index = position in Settings::colors.
enum BuiltInColor { kBlue, kRed, kGold, kBuiltInColors };

// A user parameter of the effect set on each spawned component: 1 value = a float, 3 or 4 = a colour (RGBA).
struct ColorParam {
    std::string name;  // as the effect exposes it: User.Minimum_Color
    int count = 0;
    float value[4] = {0, 0, 0, 1};
};

struct Color {
    std::string name;                // what <spark>_color names: lowercase letters, digits, _
    std::string path;                // the Niagara system: /Game/.../NS_X.NS_X
    std::vector<ColorParam> params;  // effect_<name>.<parameter> = r, g, b[, a] (or one number)
};

struct Spark {
    bool on = true;
    int color = kBlue;       // index in Settings::colors
    float scale = 1.5f;      // 0.5 to 3
    int delay = 1;           // frames after the electric starts
    bool untilEnd = false;   // re-spawn until the move ends, else for `duration` frames
    int duration = 15;       // 1 to 120
    int every = 3;           // frames between two spawns: 0 = once, 2 to 10
    int max = 20;            // spawns per move, 1 to 50
};

struct Settings {
    bool enabled = true;
    bool log = false;                    // MishimaSparks.log written (off by default)
    bool logMoves = false;               // every move change in the log (to compare with probe.py)
    bool t8vfxKeeps = true;              // T8Mods loaded too: Kazuya's and Devil Jin's sparks are left to it
    std::vector<Spark> spark;            // one per rules::All() entry
    std::vector<Color> colors;           // the built-in ones first, then the ini's own effect_<name>
    std::vector<std::string> sounds;     // Wwise events played when a spark's first effect appears
    int ColorIndex(const std::string& name) const;  // -1 if no such colour (case-insensitive)
};

// The settings in force (never freed: a reload publishes a new copy). Any thread.
const Settings& Current();
// Reads the ini, writing it first with the defaults if it is missing. `report` says what happened.
void Load(const std::wstring& path, std::string& report);
// Re-reads the ini if it changed since the last read; true when new settings are in force.
bool ReloadIfChanged(std::string& report);

}  // namespace ms::settings
