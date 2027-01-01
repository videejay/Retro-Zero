#include "wifi_pause.h"

#include "home_path.h"

#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

namespace {

// $1 marks that Wi-Fi has to be turned on again and names the helper in charge:
// a newer one takes over. Signals are ignored so that stopping the whole service
// still restores Wi-Fi. Some devices refuse to reconnect for a minute after a
// longer break, and NetworkManager gives up on that, hence the retries.
constexpr const char *kHelper = R"sh(
trap '' HUP INT TERM
export LC_ALL=C
mark=$1
radio() { nmcli radio wifi "$@" </dev/null 2>/dev/null; }
mine() { [ "$(cat "$mark" 2>/dev/null)" = $$ ]; }
connected() { nmcli -t -f TYPE,STATE dev </dev/null 2>/dev/null | grep -qx wifi:connected; }

retry=yes
if [ "$2" = pause ]; then
    if [ ! -e "$mark" ]; then
        [ "$(radio)" = enabled ] || exit 0
        connected || retry=
    fi
    echo $$ > "$mark"
    if ! radio off; then
        echo 'wifi: not allowed to turn it off'
        rm -f "$mark"
        exit 1
    fi
    echo 'wifi: off while playing'
    read -r _
else
    echo $$ > "$mark"
fi

radio on || exit 1
echo 'wifi: on again'
n=0
while [ "$retry" ] && [ $n -lt 150 ] && mine && [ "$(radio)" = enabled ] && ! connected; do
    sleep 1
    n=$((n + 1))
    if [ $((n % 15)) = 0 ] && mine; then
        radio off
        sleep 1
        mine && radio on
    fi
done
if mine; then rm -f "$mark"; fi
)sh";

pid_t g_finishing = -1; // helper that may still be reconnecting

pid_t run_helper(const char *mode, int input)
{
    const char *argv[] = {"sh", "-c", kHelper, "sh", home_path(".cp0-libretro.wifi-off"), mode, nullptr};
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

// Collects the previous helper if it is done.
void reap_finished()
{
    if (g_finishing > 0 && waitpid(g_finishing, nullptr, WNOHANG) != 0) g_finishing = -1;
}

} // namespace

WifiPause::WifiPause(bool enabled)
{
    reap_finished();
    int ends[2];
    if (!enabled || pipe2(ends, O_CLOEXEC) != 0) return;
    helper_ = run_helper("pause", ends[0]);
    close(ends[0]);
    pipe_ = ends[1];
}

WifiPause::~WifiPause()
{
    if (pipe_ >= 0) close(pipe_);
    // Reconnecting takes a while; the launcher does not wait for it.
    if (helper_ > 0) g_finishing = helper_;
    reap_finished();
}

void WifiPause::recover()
{
    if (access(home_path(".cp0-libretro.wifi-off"), F_OK) != 0) return;
    g_finishing = run_helper("resume", -1);
}
