#pragma once
#include <string>
#include <vector>

// MishimaSparks.ini, next to the .asi: one switch and the look of each spark (same keys as mishima-pewgf's
// T8Mods.ini), the effects and the sound. Written with the defaults when missing; re-read when saved.
namespace ms::settings {

enum Color { kBlue, kRed, kGold, kColors };
extern const char* const kColorNames[kColors];

struct Spark {
    bool on = true;
    int color = kBlue;
    float scale = 1.5f;      // 0.5 to 3
    int delay = 1;           // frames after the electric starts
    bool untilEnd = false;   // re-spawn until the move ends, else for `duration` frames
    int duration = 15;       // 1 to 120
    int every = 3;           // frames between two spawns: 0 = once, 2 to 10
    int max = 20;            // spawns per move, 1 to 50
};

struct Settings {
    bool enabled = true;
    bool logMoves = false;               // every move change in the log (to compare with probe.py)
    std::vector<Spark> spark;            // one per rules::All() entry
    std::string effect[kColors];         // Niagara system path per colour
    std::vector<std::string> sounds;     // Wwise events played when a spark's first effect appears
};

// The settings in force (never freed: a reload publishes a new copy). Any thread.
const Settings& Current();
// Reads the ini, writing it first with the defaults if it is missing. `report` says what happened.
void Load(const std::wstring& path, std::string& report);
// Re-reads the ini if it changed since the last read; true when new settings are in force.
bool ReloadIfChanged(std::string& report);

}  // namespace ms::settings
