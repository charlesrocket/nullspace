#include "config.h"
#include "controller.h"
#include "help.h"
#include "keymap.h"
#include "log.h"
#include "manager.h"
#include "server.h"
#include "spawn.h"
#include "wallpaper.h"
#ifdef XWAYLAND
#include "xwayland.h"
#endif

#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <wayland-server-core.h>
#include <wayland-util.h>
#include <wlr/backend.h>
#include <wlr/backend/headless.h>
#include <wlr/backend/multi.h>
#include <wlr/backend/wayland.h>
#if WLR_HAS_X11_BACKEND
#include <wlr/backend/x11.h>
#endif

#ifndef VERSION
#define VERSION "dirty"
#endif

#define LOG_TOPIC       "compositor"
#define HEADLESS_WIDTH  1280
#define HEADLESS_HEIGHT 720

static void headless_size(unsigned int* w, unsigned int* h) {
    *w = HEADLESS_WIDTH;
    *h = HEADLESS_HEIGHT;

    const char* s = getenv("NULLSPACE_HEADLESS_SIZE"); // "1920x1080"
    char buf[32];
    if (s == NULL || strlcpy(buf, s, sizeof(buf)) >= sizeof(buf)) return;

    char* x = strchr(buf, 'x');
    if (x == NULL) return;

    *x++ = '\0';

    const char *werr = NULL, *herr = NULL;
    const unsigned int ww = (unsigned int)strtonum(buf, 1, 16384, &werr);
    const unsigned int hh = (unsigned int)strtonum(x, 1, 16384, &herr);

    if (werr == NULL && herr == NULL) {
        *w = ww;
        *h = hh;
    }
}

static int on_term(int sig, void* data) {
    (void)sig;

    wl_display_terminate(data);
    return 0;
}

static void startup(void* data) {
    (void)data;

    if (config.cmd_start != NULL && config.cmd_start[0] != '\0')
        spawn_shell(config.cmd_start);
}

static void start_topbar(void* data) {
    (void)data;

    if (spawn_shell("quickshell -c topbar --no-duplicate") == 0)
        log_info("TopBar started");
}

static void on_sigchld(int sig) {
    (void)sig;

    const int saved = errno;
    while (waitpid(-1, NULL, WNOHANG) > 0) {}
    errno = saved;
}

static void create_default_output(struct wlr_backend* backend, void* data) {
    bool* done = data;
    if (*done) { return; }

    if (wlr_backend_is_wl(backend)) {
        if (!wl_list_empty(&server.outputs)) {
            *done = true;
            return;
        }

        wlr_wl_output_create(backend);
        *done = true;
    } else if (wlr_backend_is_headless(backend)) {
        unsigned int w = 0, h = 0;
        headless_size(&w, &h);
        wlr_headless_add_output(backend, w, h);
        *done = true;
    }
#if WLR_HAS_X11_BACKEND
    else if (wlr_backend_is_x11(backend)) {
        wlr_x11_output_create(backend);
        *done = true;
    }
#endif
}

static int usage(void) {
    char buf[256];

    int n = snprintf(
        buf, sizeof(buf),
        "Usage: nullspace [OPTION]\n"
        "Options:\n"
        "  -c, --config <PATH>\n"
        "  -d, --dump-keys\n"
        "  -v, --version\n"
    );

    if (n > 0) {
        size_t len = (size_t)n < sizeof(buf) ? (size_t)n : sizeof(buf) - 1;
        (void)!write(STDERR_FILENO, buf, len);
    }

    return EXIT_FAILURE;
}

int main(int argc, char* argv[]) {
    static const struct option long_opts[] = {
        {   "config", required_argument, NULL, 'c'},
        {"dump-keys",       no_argument, NULL, 'd'},
        {  "version",       no_argument, NULL, 'v'},
        {       NULL,                 0, NULL,   0},
    };

    log_init();

    const char* config_arg = NULL;
    bool dump_keys = false;
    int opt = 0;

    opterr = 0;
    while ((opt = getopt_long(argc, argv, "c:dv", long_opts, NULL)) != -1) {
        switch (opt) {
            case 'c': config_arg = optarg; break;
            case 'd': dump_keys = true; break;
            case 'v': puts("nullspace version " VERSION); return EXIT_SUCCESS;
            default: return usage();
        }
    }

    if (optind < argc) {
        log_warn("Unexpected argument '%s'", argv[optind]);
        return usage();
    }

    if (config_arg && (*config_arg == '\0' || *config_arg == '=')) {
        log_warn("Bad config path '%s' (use -c PATH)", config_arg);
        return usage();
    }

    if (dump_keys)
        return config_dump_keys(STDOUT_FILENO) ? EXIT_SUCCESS : EXIT_FAILURE;

    log_info("Nullspace version %s", VERSION);
    config_init(config_arg);

    (void)signal(SIGPIPE, SIG_IGN);

    struct sigaction sa_chld = {
        .sa_handler = on_sigchld, .sa_flags = SA_RESTART
    };

    sigemptyset(&sa_chld.sa_mask);
    sigaction(SIGCHLD, &sa_chld, NULL);

    const char* outer_wl = getenv("WAYLAND_DISPLAY");
    char* saved_wl = outer_wl ? strdup(outer_wl) : NULL;

    struct wl_display* display = wl_display_create();
    if (display == NULL) {
        log_err("Failed to create wl_display");
        free(saved_wl);
        config_finish();
        return 1;
    }

    struct wl_event_loop* loop = wl_display_get_event_loop(display);
    wl_event_loop_add_signal(loop, SIGTERM, on_term, display);
    wl_event_loop_add_signal(loop, SIGINT, on_term, display);
    wl_event_loop_add_signal(loop, SIGHUP, on_term, display);

    setenv("XDG_SESSION_TYPE", "wayland", 0);
    setenv("XDG_SESSION_DESKTOP", "Nullspace", 0);
    setenv("XDG_CURRENT_DESKTOP", "Nullspace", 0);

    setenv("QT_WAYLAND_DISABLE_WINDOWDECORATION", "1", 1);
    setenv("QT_QPA_PLATFORMTHEME", "qt6ct", 0);
    setenv("QT_QPA_PLATFORM", "wayland;xcb", 0);
    setenv("GDK_BACKEND", "wayland,x11,*", 0);

    wm_init();
    keymap_init();
    keymap_set_layout_callback(wm_set_kb_layout);

    if (server_init(display) < 0) {
        log_err("Failed server start");
        wl_display_destroy(display);
        free(saved_wl);
        config_finish();
        return 1;
    }

    const char* socket = wl_display_add_socket_auto(display);
    if (socket == NULL) {
        log_err("Failed to create Wayland socket (is XDG_RUNTIME_DIR set?)");
        server_finish();
        wl_display_destroy(display);
        free(saved_wl);
        config_finish();
        return 1;
    }

    setenv("WAYLAND_DISPLAY", socket, 1);
    log_info("Display socket is '%s'", socket);

#ifdef XWAYLAND
    if (config.xwayland)
        if (!xwayland_init(display)) log_warn("Xwayland is not ready");

#endif

    wallpaper_worker_init();
    wm_set_wallpaper_path(wm.wallpaper.path);

    {
        bool created = false;
        wlr_multi_for_each_backend(
            server.backend, create_default_output, &created
        );

        if (!created) log_info("No default output requested");
    }

    if (config_default_was_written()) help_schedule();

    wl_event_loop_add_idle(server.event_loop, startup, NULL);
    wl_event_loop_add_idle(server.event_loop, start_topbar, NULL);
    log_info("Entering event loop");
    wl_display_run(display);

    log_info("Shutting down");

    wl_display_destroy_clients(display);
    help_finish();

#ifdef XWAYLAND
    if (config.xwayland) xwayland_finish();
#endif

    server_detach_listeners();
    wlr_backend_destroy(server.backend);

    server_finish();
    keymap_destroy();
    wm_finish();
    config_finish();
    wl_display_destroy(display);

    free(saved_wl);
    return 0;
}
