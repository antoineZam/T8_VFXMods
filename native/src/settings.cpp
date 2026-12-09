#include "settings.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>

#include "rules.h"

namespace ms::settings {

int Settings::ColorIndex(const std::string& name) const {
    for (size_t i = 0; i < colors.size(); ++i)
        if (_stricmp(colors[i].name.c_str(), name.c_str()) == 0) return static_cast<int>(i);
    return -1;
}

namespace {

ColorParam Rgb(const char* name, float r, float g, float b) {
    ColorParam p;
    p.name = name;
    p.count = 4;
    p.value[0] = r, p.value[1] = g, p.value[2] = b, p.value[3] = 1;
    return p;
}

const char* const kHitSpark = "/Game/Effect/Polariswork/Common/NiagaraSystem/ns_ef_cmnhit00.ns_ef_cmnhit00";

// blue / red / gold: the sparks of mishima-pewgf (they cannot be recoloured: see the Obsidian note on spark colours).
// The others: the game's own hit spark, whose colour parameter User.PolarisColor (the way the game colours its hits)
// takes any colour (effect_<name>.polariscolor = r, g, b). Tested in game: purple shows (2026-12-09).
const std::vector<Color>& BuiltIn() {
    static const std::vector<Color> kColors = {
        {"blue", "/Game/Effect/Polariswork/Common/NiagaraSystem/ns_ef_cmnSpecialShot22.ns_ef_cmnSpecialShot22", {}},
        {"red", "/Game/Effect/PolarisKGRwork/Common/NiagaraSystem/ns_ef_cmnSpecialShot22_Red.ns_ef_cmnSpecialShot22_Red", {}},
        {"gold", "/Game/Effect/PolarisV108Work/Common/NiagaraSystem/NS_EF_SpecialParticle03.NS_EF_SpecialParticle03", {}},
        {"purple", kHitSpark, {Rgb("User.PolarisColor", 0.45f, 0.05f, 0.9f)}},
        {"pink", kHitSpark, {Rgb("User.PolarisColor", 1.0f, 0.2f, 0.6f)}},
        {"green", kHitSpark, {Rgb("User.PolarisColor", 0.1f, 0.9f, 0.2f)}},
        {"cyan", kHitSpark, {Rgb("User.PolarisColor", 0.1f, 0.8f, 1.0f)}},
        {"orange", kHitSpark, {Rgb("User.PolarisColor", 1.0f, 0.4f, 0.05f)}},
        {"white", kHitSpark, {Rgb("User.PolarisColor", 1.0f, 1.0f, 1.0f)}},
    };
    return kColors;
}
const char* const kDefaultSound = "Play_SE_Just,Play_SE_Just";

bool ValidColorName(const std::string& n) {
    if (n.empty() || n.size() > 32) return false;
    for (char c : n)
        if (!(islower(static_cast<unsigned char>(c)) || isdigit(static_cast<unsigned char>(c)) || c == '_')) return false;
    return true;
}

std::string Num(double x);

std::atomic<const Settings*> g_current{nullptr};
std::mutex g_mu;  // Load / ReloadIfChanged
std::wstring g_path;
FILETIME g_lastWrite{};
std::vector<const Settings*> g_all;  // every published copy, kept alive

Settings Defaults() {
    Settings s;
    for (const rules::Rule& r : rules::All()) {
        Spark sp;
        if (std::string(r.key) == "devil_jin_pewgf") sp.color = kRed;  // like his own spark
        s.spark.push_back(sp);
    }
    s.colors = BuiltIn();
    s.sounds = {"Play_SE_Just", "Play_SE_Just"};
    return s;
}

std::string DefaultText(const Settings& d) {
    std::ostringstream o;
    o << "; =====================================================================\n"
         ";  MishimaSparks.ini - settings of MishimaSparks.asi: the Mishima sparks without T8VFX or T8Mods.\n"
         ";  Change a value and save: it applies in game at once (MishimaSparks.log says so).\n"
         ";  Delete this file to get the defaults back (it is written again at the next start).\n"
         "; =====================================================================\n\n"
         "; 1 = on / 0 = every spark off\n"
         "enabled = 1\n\n"
         "; ---------------- SPARKS ----------------\n"
         "; <spark> = 1 on / 0 off ; _color = a colour below (blue, red, gold, purple, pink, green, cyan, orange, white,\n"
         "; or your own) ;\n"
         "; _delay = frames after the electric starts ;\n"
         "; _until_end 1 = until the move ends / 0 = _duration game frames (1-120) ; _scale 0.5-3 ;\n"
         "; _every = frames between two sparks (0 once, 2-10) ; _max = sparks per move (1-50)\n";
    const auto& all = rules::All();
    for (size_t i = 0; i < all.size(); ++i) {
        const Spark& s = d.spark[i];
        std::string k = all[i].key;
        char scale[16];
        snprintf(scale, sizeof scale, "%g", s.scale);
        o << "; " << all[i].fighter << " - " << all[i].what << "\n"
          << k << " = " << (s.on ? 1 : 0) << "\n"
          << k << "_color = " << d.colors[s.color].name << "\n"
          << k << "_delay = " << s.delay << "\n"
          << k << "_until_end = " << (s.untilEnd ? 1 : 0) << "\n"
          << k << "_duration = " << s.duration << "\n"
          << k << "_scale = " << scale << "\n"
          << k << "_every = " << s.every << "\n"
          << k << "_max = " << s.max << "\n";
    }
    o << "\n; ---------------- LOOK AND SOUND ----------------\n"
         "; Wwise events played when a spark's first effect appears (comma-separated, empty = no sound)\n"
         "sound = "
      << kDefaultSound
      << "\n\n"
         "; ---------------- COLOURS ----------------\n"
         "; Each colour is a Niagara effect of the game. blue / red / gold = the sparks of mishima-pewgf (they cannot be\n"
         "; recoloured). purple / pink / green / cyan / orange / white = the game's own hit spark, whose colour parameter\n"
         "; polariscolor takes any colour: red, green, blue, from 0 (above 1 glows more; black cannot show on a glowing\n"
         "; effect). Make your own the same way, e.g.:\n"
         ";   effect_violet = /Game/Effect/Polariswork/Common/NiagaraSystem/ns_ef_cmnhit00.ns_ef_cmnhit00\n"
         ";   effect_violet.polariscolor = 0.6, 0, 1\n"
         "; then <spark>_color = violet. effect_<name> = <effect path> can name any other effect of the game, and\n"
         "; effect_<name>.<parameter> = r, g, b (or one number) sets a parameter that effect exposes. An effect that is not in\n"
         "; memory is loaded by the game at the start of the next match (or when this file is saved), then kept loaded.\n";
    for (const Color& c : d.colors) {
        o << "effect_" << c.name << " = " << c.path << "\n";
        for (const ColorParam& p : c.params) {
            std::string pn = p.name.rfind("User.", 0) == 0 ? p.name.substr(5) : p.name;
            for (char& ch : pn) ch = static_cast<char>(tolower(static_cast<unsigned char>(ch)));
            o << "effect_" << c.name << "." << pn << " =";
            for (int i = 0; i < p.count; ++i) o << (i ? ", " : " ") << Num(p.value[i]);
            o << "\n";
        }
    }
    o << "\n; 1 = every move change in MishimaSparks.log (to compare with mishima-pewgf/probe.py)\n"
         "log_moves = 0\n";
    return o.str();
}

std::string Trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

std::string Num(double x) {
    char b[32];
    snprintf(b, sizeof b, "%g", x);
    return b;
}

// A number key: clamped into [lo, hi]; a value that is not a number keeps `keep` (the value in force). What was
// changed or refused goes to `notes`.
double NumberKey(const std::string& key, const std::string& v, double lo, double hi, double keep, bool integer,
                 std::string& notes) {
    char* end;
    double x = integer ? static_cast<double>(strtol(v.c_str(), &end, 10)) : strtod(v.c_str(), &end);
    if (end == v.c_str() || !Trim(end).empty()) {
        notes += " " + key + " = " + v + ": not a number, " + Num(keep) + " kept;";
        return keep;
    }
    if (x < lo || x > hi) {
        double c = x < lo ? lo : hi;
        notes += " " + key + " = " + v + ": outside " + Num(lo) + "-" + Num(hi) + ", " + Num(c) + " used;";
        return c;
    }
    return x;
}

int IntKey(const std::string& key, const std::string& v, int lo, int hi, int keep, std::string& notes) {
    return static_cast<int>(NumberKey(key, v, lo, hi, keep, true, notes));
}

// Each key in the file gives its value; a key missing from the file takes its default; a value that cannot be
// used (unknown colour, not a number) keeps the one in force (`previous`), so a typo while playing changes nothing.
Settings Parse(const std::string& text, const Settings& previous, std::string& notes) {
    Settings s = Defaults();
    std::map<std::string, std::string> kv;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        size_t c = line.find_first_of(";#");
        if (c != std::string::npos) line.resize(c);
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = Trim(line.substr(0, eq)), v = Trim(line.substr(eq + 1));
        for (char& ch : k) ch = static_cast<char>(tolower(static_cast<unsigned char>(ch)));
        if (!k.empty()) kv[k] = v;
    }
    auto get = [&](const std::string& k, std::string& v) {
        auto it = kv.find(k);
        if (it == kv.end()) return false;
        v = it->second;
        return true;
    };
    std::string v;
    if (get("enabled", v)) s.enabled = IntKey("enabled", v, 0, 1, previous.enabled, notes) != 0;
    if (get("log_moves", v)) s.logMoves = IntKey("log_moves", v, 0, 1, previous.logMoves, notes) != 0;
    if (get("sound", v)) {
        s.sounds.clear();
        std::istringstream list(v);
        std::string ev;
        while (std::getline(list, ev, ','))
            if (!Trim(ev).empty()) s.sounds.push_back(Trim(ev));
    }
    // Colours: effect_<name> = <path> changes a built-in one or adds one.
    for (const auto& [key, value] : kv) {
        if (key.rfind("effect_", 0) != 0) continue;
        std::string n = key.substr(7);
        if (n.find('.') != std::string::npos) continue;  // a parameter: below, once every colour is known
        if (!ValidColorName(n) || value.empty() || value[0] != '/') {
            notes += " " + key + " = " + value + ": a colour needs a name of lowercase letters, digits, _ and an effect "
                     "path starting with /Game/, ignored;";
            continue;
        }
        int idx = s.ColorIndex(n);
        if (idx < 0) {
            s.colors.push_back({n, value, {}});
        } else if (_stricmp(s.colors[idx].path.c_str(), value.c_str()) != 0) {
            s.colors[idx].path = value;
            s.colors[idx].params.clear();  // the built-in parameters belong to the built-in effect
        }
    }
    // effect_<name>.<parameter> = r, g, b[, a] (a colour) or one number (a float): set on each spawned effect.
    for (const auto& [key, value] : kv) {
        size_t dot = key.find('.');
        if (key.rfind("effect_", 0) != 0 || dot == std::string::npos) continue;
        std::string cn = key.substr(7, dot - 7), pn = Trim(key.substr(dot + 1));
        int idx = s.ColorIndex(cn);
        std::vector<float> nums;
        std::string list = value;
        for (char& ch : list)
            if (ch == ',') ch = ' ';
        std::istringstream in2(list);
        std::string tok;
        bool bad = false;
        while (in2 >> tok) {
            char* end;
            double x = strtod(tok.c_str(), &end);
            if (*end) bad = true;
            nums.push_back(static_cast<float>(x));
        }
        if (idx < 0 || pn.empty() || bad || !(nums.size() == 1 || nums.size() == 3 || nums.size() == 4)) {
            notes += " " + key + " = " + value + (idx < 0 ? ": no such colour" : ": needs 1 number, or r, g, b[, a]") +
                     ", ignored;";
            continue;
        }
        ColorParam p;
        p.name = pn.rfind("user.", 0) == 0 ? "User." + pn.substr(5) : "User." + pn;
        p.count = nums.size() == 1 ? 1 : 4;
        for (size_t i = 0; i < nums.size(); ++i) p.value[i] = nums[i];
        auto& params = s.colors[idx].params;
        bool replaced = false;
        for (ColorParam& q : params)
            if (_stricmp(q.name.c_str(), p.name.c_str()) == 0) {  // keeps the effect's own spelling of the name
                q.count = p.count;
                std::copy(p.value, p.value + 4, q.value);
                replaced = true;
            }
        if (!replaced) params.push_back(p);
    }
    std::string names;
    for (const Color& c : s.colors) names += (names.empty() ? "" : ", ") + c.name;
    const auto& all = rules::All();
    for (size_t i = 0; i < all.size(); ++i) {
        Spark& sp = s.spark[i];
        const Spark& was = previous.spark[i];
        std::string k = all[i].key;
        if (get(k, v)) sp.on = IntKey(k, v, 0, 1, was.on, notes) != 0;
        if (get(k + "_color", v)) {
            int found = s.ColorIndex(v);
            if (found >= 0) {
                sp.color = found;
            } else {
                // the colour in force, by name (it may have moved, or be gone if its effect_ line was removed)
                const std::string& keep = previous.colors[was.color].name;
                int kept = s.ColorIndex(keep);
                sp.color = kept >= 0 ? kept : sp.color;
                notes += " " + k + "_color = " + v + ": unknown colour (" + names + "), " + s.colors[sp.color].name +
                         " kept;";
            }
        }
        if (get(k + "_delay", v)) sp.delay = IntKey(k + "_delay", v, 0, 60, was.delay, notes);
        if (get(k + "_until_end", v)) sp.untilEnd = IntKey(k + "_until_end", v, 0, 1, was.untilEnd, notes) != 0;
        if (get(k + "_duration", v)) sp.duration = IntKey(k + "_duration", v, 1, 120, was.duration, notes);
        if (get(k + "_scale", v))
            sp.scale = static_cast<float>(NumberKey(k + "_scale", v, 0.5, 3.0, was.scale, false, notes));
        if (get(k + "_every", v)) {
            sp.every = IntKey(k + "_every", v, 0, 10, was.every, notes);
            if (sp.every == 1) {
                sp.every = 2;
                notes += " " + k + "_every = 1: 2 used (0 = once, or 2 to 10);";
            }
        }
        if (get(k + "_max", v)) sp.max = IntKey(k + "_max", v, 1, 50, was.max, notes);
    }
    return s;
}

std::string Summary(const Settings& s) {
    std::string out = s.enabled ? "on" : "ALL OFF";
    const auto& all = rules::All();
    for (size_t i = 0; i < all.size(); ++i) {
        const Spark& sp = s.spark[i];
        char b[160];
        snprintf(b, sizeof b, "; %s %s %s x%g delay %d %s every %d max %d", all[i].key, sp.on ? "on" : "OFF",
                 s.colors[sp.color].name.c_str(), sp.scale, sp.delay,
                 sp.untilEnd ? "until the move ends" : ("for " + std::to_string(sp.duration) + "f").c_str(), sp.every,
                 sp.max);
        out += b;
    }
    out += "; colours";
    for (size_t c = 0; c < s.colors.size(); ++c) out += (c ? ", " : " ") + s.colors[c].name;
    out += "; sound";
    for (const std::string& e : s.sounds) out += " " + e;
    if (s.sounds.empty()) out += " none";
    return out;
}

void Publish(Settings s) {
    const Settings* p = new Settings(std::move(s));
    g_all.push_back(p);
    g_current = p;
}

bool LastWrite(FILETIME& out) {
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(g_path.c_str(), GetFileExInfoStandard, &a)) return false;
    out = a.ftLastWriteTime;
    return true;
}

bool ReadText(std::string& text) {
    std::ifstream f(g_path, std::ios::binary);
    if (!f) return false;
    std::ostringstream o;
    o << f.rdbuf();
    text = o.str();
    return true;
}

}  // namespace

const Settings& Current() {
    const Settings* p = g_current.load();
    if (!p) {
        std::lock_guard<std::mutex> lock(g_mu);
        if (!g_current.load()) Publish(Defaults());
        p = g_current.load();
    }
    return *p;
}

void Load(const std::wstring& path, std::string& report) {
    std::lock_guard<std::mutex> lock(g_mu);
    g_path = path;
    std::string text, notes;
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        std::string def = DefaultText(Defaults()), crlf;
        for (char c : def) {
            if (c == '\n') crlf += '\r';
            crlf += c;
        }
        std::ofstream f(path, std::ios::binary);
        f << crlf;
        report = f ? "written with the defaults; " : "missing and cannot be written: defaults in force; ";
    }
    if (!ReadText(text)) {
        Publish(Defaults());
        report += "cannot be read: defaults in force: " + Summary(*g_current.load());
        return;
    }
    LastWrite(g_lastWrite);
    Publish(Parse(text, Defaults(), notes));
    report += "read: " + Summary(*g_current.load()) + (notes.empty() ? "" : " | NOT AS WRITTEN:" + notes);
}

bool ReloadIfChanged(std::string& report) {
    std::lock_guard<std::mutex> lock(g_mu);
    FILETIME now;
    if (g_path.empty() || !LastWrite(now) || CompareFileTime(&now, &g_lastWrite) == 0) return false;
    std::string text, notes;
    if (!ReadText(text)) return false;  // being written: next time
    g_lastWrite = now;
    Publish(Parse(text, *g_current.load(), notes));
    report = "re-read: " + Summary(*g_current.load()) + (notes.empty() ? "" : " | NOT AS WRITTEN:" + notes);
    return true;
}

}  // namespace ms::settings
