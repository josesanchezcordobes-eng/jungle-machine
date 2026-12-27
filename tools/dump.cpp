#include "../src/brk.hpp"
#include <cstdio>
int main(int c, char **v) {
    for (int i = 1; i < c; i++) {
        auto b = jb::load_break(v[i], v[i], 0, 0, 55);
        if (!b) { printf("%s: ERROR\n", v[i]); continue; }
        printf("%-44s %.1f bpm %d steps %d slices parts %d\n", b->name.c_str(), b->bpm, b->steps, (int)b->sl.size(), b->parts);
        for (int s = 0; s < b->steps; s++) { if (s % 16 == 0) printf(s ? "|" : "   "); putchar(b->at[s] < 0 ? '.' : " KShgp"[b->sl[b->at[s]].role]); }
        printf("\n");
    }
}
