/* Desktop debug host: runs Battlefield: Bad Company 2 on Linux x86-64 (Xvfb + lavapipe in Docker).
 * usage: achost <game folder>/BFBC2Game.exe [user_dir] */
#include "tmrt.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <signal.h>
#include <unistd.h>
#include <pthread.h>

/* Optional host test input driver: TM_HOST_CLICKS="sec:nx:ny,sec:nx:ny,..." (e.g. "20:0.41:0.12,24:0.50:0.50") */
static void *host_clicks_thread(void *arg) {
    const char *spec = (const char *)arg;
    char buf[512]; snprintf(buf, sizeof buf, "%s", spec);
    int elapsed = 0;
    char *save = NULL;
    for (char *p = strtok_r(buf, ",", &save); p; p = strtok_r(NULL, ",", &save)) {
        int sec = 0; float nx = 0, ny = 0;
        if (sscanf(p, "%d:%f:%f", &sec, &nx, &ny) == 3) {
            if (sec > elapsed) { sleep((unsigned)(sec - elapsed)); elapsed = sec; }
            TM_INFO("[host-click] t=%ds click (%.3f, %.3f)", sec, nx, ny);
            tm_input_mouse(nx, ny, 0, 0); usleep(150000);
            tm_input_mouse(nx, ny, 1, 0); usleep(150000);
            tm_input_mouse(nx, ny, 0, 0);
        }
    }
    return NULL;
}

static void on_sig(int sig, siginfo_t *si, void *uc) {
    (void)uc; uintptr_t a = (uintptr_t)si->si_addr, b = (uintptr_t)g_mem_base;
    char m[128];
    if (sig == SIGUSR1) {
        snprintf(m, sizeof m, "SIGUSR1 sample func %08X tid %u", g_cur_func, tm_thread_id());
        tm_dump_state(m); fflush(stderr); return;
    }
    if (a >= b && a < b + 0x100000000ull) snprintf(m, sizeof m, "signal %d at guest %08X in func %08X", sig, (unsigned)(a - b), g_cur_func);
    else snprintf(m, sizeof m, "signal %d at host %p in func %08X", sig, si->si_addr, g_cur_func);
    tm_dump_state(m); fflush(stderr); _exit(139);
}
void *dxvkCreateTestWindow(void);
void ac_d3d9_set_window(void *window, int available);
void tm_user32_set_screen(int w, int h);
int main(int argc, char **argv) {
    struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_sigaction = on_sig; sa.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &sa, 0); sigaction(SIGBUS, &sa, 0); sigaction(SIGFPE, &sa, 0); sigaction(SIGILL, &sa, 0); sigaction(SIGUSR1, &sa, 0);
    if (argc < 2) { fprintf(stderr, "usage: %s <game>/BFBC2Game.exe [user_dir]\n", argv[0]); return 2; }
    if (getenv("TM_TRACE")) tm_log_level = TM_LOG_TRACE;
    char game[1024]; snprintf(game, sizeof game, "%s", argv[1]);
    char *s = strrchr(game, '/'); if (s) *s = 0; else strcpy(game, ".");
    const char *user = argc > 2 ? argv[2] : "/tmp/bfbc2-user";
    char temp[1100]; snprintf(temp, sizeof temp, "%s/Temp", user);
    tm_path_set_roots(game, user, temp);
    tm_user32_set_screen(1280, 720);
    if (getenv("DISPLAY")) {
        void *w = dxvkCreateTestWindow();
        if (w) ac_d3d9_set_window(w, 1); else fprintf(stderr, "no X display: rendering unavailable\n");
    }
    const char *clicks = getenv("TM_HOST_CLICKS");
    if (clicks && *clicks) {
        pthread_t ct; pthread_create(&ct, NULL, host_clicks_thread, (void *)clicks); pthread_detach(ct);
    }
    int r = tm_run(argv[1]);
    fprintf(stderr, "tm_run returned %d\n", r);
    return r;
}
