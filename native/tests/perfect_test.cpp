// Reads input histories (one per line: hex words, newest first) and prints, per line, the bits PerfectInput gives
// for button 2 and button 3. tests\check_perfect.py compares them with mishima-pewgf/probe.py perfect_input().
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../src/track.h"

using namespace ms::track;

int main() {
    char line[1024];
    while (fgets(line, sizeof line, stdin)) {
        History h;
        uint32_t words[16];
        int n = 0;
        char* ctx = nullptr;
        for (char* tok = strtok_s(line, " \r\n", &ctx); tok && n < 16; tok = strtok_s(nullptr, " \r\n", &ctx))
            words[n++] = static_cast<uint32_t>(strtoul(tok, nullptr, 16));
        for (int i = n - 1; i >= 0; --i) h.Push(words[i]);  // oldest first, so words[0] ends up newest
        printf("%x %x\n", PerfectInput(h, BUTTON_2), PerfectInput(h, BUTTON_3));
    }
    return 0;
}
