// Host test for full-screen MHD+ Suite actions in source/fullscreen/native/src/library.cpp.
// Fires every button defined in surface_assets.h's mhd_controls[] against the real ID6LibraryLab
// plugin and asserts the exact worker binary, mode flag, and argument passed to launch().
#include "fake_bmw.h"
#include "surface_assets.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string>
#include <string.h>
#include <unistd.h>
#include <vector>

#define DIAGNOSTIC_WORKER_H
static std::vector<std::string> launched_args;
static inline pid_t launch(const char *const *args, int) {
    launched_args.clear();
    for (size_t i = 0; args && args[i]; ++i) launched_args.push_back(args[i]);
    return -1;
}

#include LIBRARY_SOURCE

static int failures;

static void check_action(const struct feature_button& button,
                         const char* worker_suffix, const char* mode, const char* value) {
    launched_args.clear();
    bmw::Parcel event;
    fake_fire(0u, static_cast<unsigned>(button.action), event);
    const bool ok = launched_args.size() == 5 &&
        launched_args[0].size() >= strlen(worker_suffix) &&
        launched_args[0].compare(launched_args[0].size() - strlen(worker_suffix),
                                 strlen(worker_suffix), worker_suffix) == 0 &&
        launched_args[1] == "--host" &&
        launched_args[3] == mode &&
        launched_args[4] == value;
    if (!ok) {
        fprintf(stderr, "FAIL '%s' (action %d): expected *%s %s %s, got:",
                button.title, button.action, worker_suffix, mode, value);
        for (size_t i = 0; i < launched_args.size(); ++i)
            fprintf(stderr, " %s", launched_args[i].c_str());
        fprintf(stderr, "\n");
        ++failures;
    }
}

int main() {
    static char storage[16];
    fake_reset();
    bmw::RHMIInterfaceVersion version = {1};
    bmw::IDispatcher& d = *reinterpret_cast<bmw::IDispatcher*>(storage);
    const bmw::Bundle& b = *reinterpret_cast<const bmw::Bundle*>(storage);
    ID6LibraryLab app(d, bmw::BasicString<char>("ID6FullMhdMaps"), 1u, 0u, version, b, b);
    app.onInit();
    app.page_ = mhd;

    const struct {
        const char* title;
        const char* worker;
        const char* mode;
        const char* value;
    } expected[] = {
        {"Map 1", "/mhd-maps-qnx", "--map", "1"},
        {"Map 2", "/mhd-maps-qnx", "--map", "2"},
        {"Map 3", "/mhd-maps-qnx", "--map", "3"},
        {"Map 4", "/mhd-maps-qnx", "--map", "4"},
        {"Exhaust open", "/exhaust-flap-worker-qnx", "--flap", "1"},
        {"Exhaust auto", "/exhaust-flap-worker-qnx", "--flap", "0"},
        {"Exhaust closed", "/exhaust-flap-worker-qnx", "--flap", "2"},
        {"Max cooling off", "/mhd-maps-qnx", "--cooling", "0"},
        {"Max cooling on", "/mhd-maps-qnx", "--cooling", "1"},
    };
    const size_t n_buttons = sizeof mhd_controls / sizeof mhd_controls[0];
    const size_t n_expected = sizeof expected / sizeof expected[0];
    if (n_buttons != n_expected) {
        fprintf(stderr, "FAIL mhd_controls size %u != %u\n",
                static_cast<unsigned>(n_buttons), static_cast<unsigned>(n_expected));
        return 1;
    }
    for (size_t i = 0; i < n_expected; ++i) {
        if (strcmp(mhd_controls[i].title, expected[i].title) != 0) {
            fprintf(stderr, "FAIL button %u title '%s' != '%s'\n",
                    static_cast<unsigned>(i), mhd_controls[i].title, expected[i].title);
            ++failures;
            continue;
        }
        check_action(mhd_controls[i], expected[i].worker, expected[i].mode, expected[i].value);
    }
    return failures ? 1 : 0;
}
