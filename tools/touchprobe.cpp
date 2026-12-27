// On a Force: is the touch of the Q-Links readable, how busy is the bus and what does reading it cost? Writes nothing.
// touchprobe [seconds]
#include "touch.hpp"
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <unistd.h>
int main(int c, char **v) {
    const int s = c > 1 ? std::atoi(v[1]) : 10;
    touch::open();
    uint32_t was = 0, names = ~0u;
    for (int i = 0; i < s * 200; i++) {
        usleep(5000);
        if (touch::down() != was || touch::names() != names) { was = touch::down(); names = touch::names(); std::printf("%6.2f s  touched %02x  FX names %02x\n", i / 200.0, was, names); }
        if (i % 200 == 199) std::printf("%d s: events %u lost %u\n", i / 200 + 1, touch::seen_events(), touch::lost_events());
        std::fflush(stdout);
    }
    timespec t;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
    std::printf("cpu %.2f %% of a core\n", (t.tv_sec + t.tv_nsec / 1e9) / s * 100);
    touch::close();
}
