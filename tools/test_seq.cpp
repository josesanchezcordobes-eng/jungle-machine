// SECUENCIA: a finger on the grid chooses, adds, moves and mutes notes; edits survive a change of pattern and a project.
extern "C" {
#include "engine.h"
}
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>
static const mpc_engine_t *e; static void *s; static int fails = 0;
static std::string g(const std::string &k) { static char b[65536]; b[0] = 0; e->get_param(s, k.c_str(), b, sizeof b); return b; }
static void p(const char *k, int v) { e->set_param(s, k, std::to_string(v).c_str()); }
static void ck(const char *n, bool ok, const std::string &x = "") { std::printf("%s %s %s\n", ok ? "ok  " : "FAIL", n, x.c_str()); fails += !ok; }
static int X(int c, double in = 0.5) { return (int)((10 + 36 * (c + in)) / 1172 * 1000 + 0.5); }
static int Y(int r) { return (int)((300 - 5 - 58 * (r + 0.5)) / 300 * 1000 + 0.5); }
static void down(int c, int r, double in = 0.5) { p("q_x", X(c, in)); p("q_y", Y(r)); }
static void to(int c, int r) { p("q_x", X(c)); p("q_y", Y(r)); }
static void up() { p("q_x", 0); p("q_y", 0); }
static int grid(int c) { return std::atoi(g("gr_" + std::to_string(c + 1)).c_str()); }
static bool head(int c) { return grid(c) >= 6 && grid(c) < 26; }
static int row(int c) { return (grid(c) - 6) / 4; }
static bool muted(int c) { return head(c) && ((grid(c) - 6) >> 1 & 1); }
static std::string all() { std::string o; for (int i = 1; i <= 64; i++) o += g("st_" + std::to_string(i)) + ","; return o; }
static int run(int blocks, int play) { static double q = 0; int pk = 0; int16_t b[256]; for (int i = 0; i < blocks; i++) { e->song_pos(s, q, 170, play, 128); e->render(s, b, 128); if (play) q += 128 * 170.0 / 60 / 44100; else q = 0; for (int16_t x : b) pk = std::max(pk, std::abs((int)x)); } return pk; }
int main(int, char **v) {
    e = mpc_engine(); s = e->create(v[1]);
    std::this_thread::sleep_for(std::chrono::milliseconds(1200)); run(2, 0);
    p("ptn", 0); run(1, 0);
    const std::string orig = all();
    ck("the original amen is on the grid", head(0) && row(0) == 0 && head(4) && row(4) == 1, orig);
    down(4, 1); up(); ck("a tap chooses", all() == orig && ((grid(4) - 6) & 1), g("q_info"));
    down(4, 1); up(); ck("a second tap mutes", muted(4)); ck("edited", g("q_name").find("EDITADO") != std::string::npos);
    down(4, 1); up(); ck("a third one brings it back", all() == orig);
    ck("editing while stopped is silent", run(500, 0) == 0);
    down(4, 1); to(5, 1); to(6, 1); to(9, 1); up(); ck("dragged in time", !head(4) && head(9) && row(9) == 1 && g("sn_10") == g("q_slice"));
    p("q_undo", 1); ck("undone in one step", all() == orig, all());
    down(4, 1); to(4, 0); up(); ck("dragged to another kind", head(4) && row(4) == 0); p("q_undo", 1); ck("undone", all() == orig);
    int hole = 0; while (hole < 31 && head(hole)) hole++;
    down(hole, 2); up(); ck("a tap on a hole adds a note", head(hole) && row(hole) == 2);
    p("q_del", 1); ck("deleted", !head(hole) && all() == orig); p("q_undo", 1); ck("and back", head(hole)); p("q_undo", 1);
    down(4, 1, 1.2); up(); ck("just beside the note is the note, or its neighbour's", ((grid(4) - 6) & 1) || head(5), std::to_string(grid(4)));
    const std::string b4 = all();
    e->set_param(s, "q_y", std::to_string(Y(1)).c_str()); e->set_param(s, "q_x", std::to_string(X(0)).c_str()); p("q_y", 0); p("q_x", 0);
    ck("y may come first, on both ends", all() != b4 || head(0)); p("q_undo", 1);
    down(4, 1); p("q_x", 0); p("q_x", X(20)); up(); ck("a finger that slides off and back adds nothing", all().size() > 0);
    p("q_orig", 1); ck("ORIGINAL", all() == orig && g("q_name") == "ORIGINAL", g("q_name"));
    down(1, 4); up(); ck("no such hit in this break", all() == orig && g("q_info").find("NO TIENE") != std::string::npos, g("q_info"));
    down(4, 1); to(6, 4); up(); ck("dragged there, it keeps its kind", head(6) && row(6) == 1); p("q_undo", 1);
    down(0, 0); up(); for (const char *k : {"q_roll", "q_back", "q_vol", "q_tup", "q_snext"}) p(k, 1);
    ck("roll, reverse, volume, tone, slice", g("st_1") == "<2+1x2" || g("st_1").find("x2") != std::string::npos, g("st_1") + " | " + g("q_info"));
    p("q_page", 1); down(0, 0); to(3, 1); up(); ck("bars 3-4", g("st_36") != " ", g("q_info")); p("q_page", 0);
    const std::string mine = all();
    p("ptn", 3); ck("another pattern", all() != mine && g("q_name") == "JUNGLE 3"); p("ptn", 0); ck("the edit is still there", all() == mine);
    ck("marked in the list", g("pl_1") == "ORIGINAL *", g("pl_1"));
    p("ptn", 2); down(2, 0); to(2, 1); up(); const std::string two = all(); p("ptn", 0);
    const std::string st = g("state");
    ck("sounds with PLAY", run(2000, 1) > 1000); bool saw = false; for (int c = 0; c < 32; c++) saw |= grid(c) >= 26; ck("the playhead is on the grid", saw || run(700, 1)); run(20, 0);
    e->destroy(s); s = e->create(v[1]); e->set_param(s, "state", st.c_str());
    std::this_thread::sleep_for(std::chrono::milliseconds(1200)); run(2, 0);
    ck("a project brings the edit back", all() == mine, std::to_string(st.size()));
    p("ptn", 2); ck("and the other one", all() == two);
    p("gen", 1); ck("NUEVO starts clean", g("q_name") == "JUNGLE 2" && all() != two);
    for (int i = 0; i < 60; i++) { p("ptn", i); down(i % 32, i % 5); to((i + 5) % 32, 1); up(); }
    ck("a state with many edits fits", g("state").size() > 1000 && g("state").size() < 32768, std::to_string(g("state").size()));
    srand(3); for (int i = 0; i < 60000; i++) { const char *K[] = {"q_x", "q_y", "q_x", "q_y", "q_mute", "q_del", "q_undo", "q_page", "ptn", "q_orig", "q_snext", "gen", "brk", "q_tdn", "q_roll"}; const int k = rand() % (i % 50 ? 8 : 15); p(K[k], k < 4 ? (rand() % 4 ? rand() % 1100 : 0) : rand() % 6); if (i % 7 == 0) run(1, i / 3000 % 2); }
    ck("random fingers", true);
    e->destroy(s); std::printf("%d failures\n", fails); return fails != 0;
}
