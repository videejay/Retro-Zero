#include "wifi_pause.h"

#include "home_path.h"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

namespace {

// $1 marks that Wi-Fi has to be turned on again. HUP, INT and TERM are ignored
// so that stopping the whole service still restores Wi-Fi.
constexpr const char *kPause = R"sh(
trap '' HUP INT TERM
export LC_ALL=C
[ "$(nmcli radio wifi </dev/null 2>/dev/null)" = enabled ] || exit 0
: > "$1"
if ! nmcli radio wifi off </dev/null; then rm -f "$1"; exit 1; fi
echo 'wifi: off while playing'
read -r _
nmcli radio wifi on </dev/null && rm -f "$1" && echo 'wifi: on again'
)sh";

constexpr const char *kRecover =
    "nmcli radio wifi on </dev/null && rm -f \"$1\" && echo 'wifi: on again'";

pid_t run_shell(const char *script, int input)
{
    const char *argv[] = {"sh", "-c", script, "sh", home_path(".cp0-libretro.wifi-off"), nullptr};
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    if (input >= 0) posix_spawn_file_actions_adddup2(&actions, input, STDIN_FILENO);
    pid_t pid = -1;
    const int error = posix_spawn(&pid, "/bin/sh", &actions, nullptr,
                                  const_cast<char **>(argv), environ);
    posix_spawn_file_actions_destroy(&actions);
    if (error) {
        std::cerr << "wifi: cannot start helper: " << std::strerror(error) << "\n";
        return -1;
    }
    return pid;
}

void wait_for(pid_t pid)
{
    while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
}

} // namespace

WifiPause::WifiPause(bool enabled)
{
    int ends[2];
    if (!enabled || pipe2(ends, O_CLOEXEC) != 0) return;
    helper_ = run_shell(kPause, ends[0]);
    close(ends[0]);
    pipe_ = ends[1];
}

WifiPause::~WifiPause()
{
    if (pipe_ >= 0) close(pipe_);
    if (helper_ > 0) wait_for(helper_);
}

void WifiPause::recover()
{
    if (access(home_path(".cp0-libretro.wifi-off"), F_OK) != 0) return;
    const pid_t pid = run_shell(kRecover, -1);
    if (pid > 0) wait_for(pid);
}
