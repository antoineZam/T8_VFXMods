#include "settings.h"

#include <windows.h>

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

const char* const kColorNames[kColors] = {"blue", "red", "gold"};

namespace {

const char* const kDefaultEffects[kColors] = {
    "/Game/Effect/Polariswork/Common/NiagaraSystem/ns_ef_cmnSpecialShot22.ns_ef_cmnSpecialShot22",
    "/Game/Effect/PolarisKGRwork/Common/NiagaraSystem/ns_ef_cmnSpecialShot22_Red.ns_ef_cmnSpecialShot22_Red",
    "/Game/Effect/PolarisV108Work/Common/NiagaraSystem/NS_EF_SpecialParticle03.NS_EF_SpecialParticle03",
};
const char* const kDefaultSound = "Play_SE_Just,Play_SE_Just";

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
    for (int c = 0; c < kColors; ++c) s.effect[c] = kDefaultEffects[c];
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
         "; <spark> = 1 on / 0 off ; _color = blue / red / gold ; _delay = frames after the electric starts ;\n"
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
          << k << "_color = " << kColorNames[s.color] << "\n"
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
      << "\n"
         "; Niagara system of each colour\n";
    for (int c = 0; c < kColors; ++c) o << "effect_" << kColorNames[c] << " = " << d.effect[c] << "\n";
    o << "\n; 1 = every move change in MishimaSparks.log (to compare with mishima-pewgf/probe.py)\n"
         "log_moves = 0\n";
    return o.str();
}

std::string Trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

int ClampInt(const std::string& v, int lo, int hi, int fallback) {
    char* end;
    long x = strtol(v.c_str(), &end, 10);
    if (end == v.c_str()) return fallback;
    return x < lo ? lo : x > hi ? hi : static_cast<int>(x);
}

float ClampFloat(const std::string& v, float lo, float hi, float fallback) {
    char* end;
    double x = strtod(v.c_str(), &end);
    if (end == v.c_str()) return fallback;
    return static_cast<float>(x < lo ? lo : x > hi ? hi : x);
}

Settings Parse(const std::string& text, std::string& notes) {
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
    if (get("enabled", v)) s.enabled = ClampInt(v, 0, 1, 1) != 0;
    if (get("log_moves", v)) s.logMoves = ClampInt(v, 0, 1, 0) != 0;
    if (get("sound", v)) {
        s.sounds.clear();
        std::istringstream list(v);
        std::string ev;
        while (std::getline(list, ev, ','))
            if (!Trim(ev).empty()) s.sounds.push_back(Trim(ev));
    }
    for (int c = 0; c < kColors; ++c)
        if (get(std::string("effect_") + kColorNames[c], v) && !v.empty()) s.effect[c] = v;
    const auto& all = rules::All();
    for (size_t i = 0; i < all.size(); ++i) {
        Spark& sp = s.spark[i];
        std::string k = all[i].key;
        if (get(k, v)) sp.on = ClampInt(v, 0, 1, 1) != 0;
        if (get(k + "_color", v)) {
            int found = -1;
            for (int c = 0; c < kColors; ++c)
                if (_stricmp(v.c_str(), kColorNames[c]) == 0) found = c;
            if (found >= 0)
                sp.color = found;
            else
                notes += " " + k + "_color: unknown colour " + v + ";";
        }
        if (get(k + "_delay", v)) sp.delay = ClampInt(v, 0, 60, sp.delay);
        if (get(k + "_until_end", v)) sp.untilEnd = ClampInt(v, 0, 1, 0) != 0;
        if (get(k + "_duration", v)) sp.duration = ClampInt(v, 1, 120, sp.duration);
        if (get(k + "_scale", v)) sp.scale = ClampFloat(v, 0.5f, 3.0f, sp.scale);
        if (get(k + "_every", v)) {
            sp.every = ClampInt(v, 0, 10, sp.every);
            if (sp.every == 1) sp.every = 2;
        }
        if (get(k + "_max", v)) sp.max = ClampInt(v, 1, 50, sp.max);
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
                 kColorNames[sp.color], sp.scale, sp.delay,
                 sp.untilEnd ? "until the move ends" : ("for " + std::to_string(sp.duration) + "f").c_str(), sp.every,
                 sp.max);
        out += b;
    }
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
        report += "cannot be read: defaults in force: " + Summary(Current());
        return;
    }
    LastWrite(g_lastWrite);
    Publish(Parse(text, notes));
    report += "read: " + Summary(*g_current.load()) + (notes.empty() ? "" : " | ignored:" + notes);
}

bool ReloadIfChanged(std::string& report) {
    std::lock_guard<std::mutex> lock(g_mu);
    FILETIME now;
    if (g_path.empty() || !LastWrite(now) || CompareFileTime(&now, &g_lastWrite) == 0) return false;
    std::string text, notes;
    if (!ReadText(text)) return false;  // being written: next time
    g_lastWrite = now;
    Publish(Parse(text, notes));
    report = "re-read: " + Summary(*g_current.load()) + (notes.empty() ? "" : " | ignored:" + notes);
    return true;
}

}  // namespace ms::settings
