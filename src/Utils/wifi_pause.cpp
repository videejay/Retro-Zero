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
// still restores Wi-Fi. After a break, connecting can fail for some minutes, and
// NetworkManager stops trying by itself, hence the explicit attempts.
constexpr const char *kHelper = R"sh(
trap '' HUP INT TERM
export LC_ALL=C
mark=$1
radio() { nmcli radio wifi "$@" </dev/null 2>/dev/null; }
mine() { [ "$(cat "$mark" 2>/dev/null)" = $$ ]; }
connected() { nmcli -t -f TYPE,STATE dev </dev/null 2>/dev/null | grep -qx wifi:connected; }

if [ "$2" = pause ]; then
    [ -e "$mark" ] || [ "$(radio)" = enabled ] || exit 0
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
waiting() { mine && [ "$(radio)" = enabled ] && ! connected; }
n=0
while [ $n -lt 10 ] && waiting; do sleep 1; n=$((n + 1)); done
end=$(($(date +%s) + 300))
while [ "$(date +%s)" -lt $end ] && waiting; do
    device=$(nmcli -t -f TYPE,DEVICE dev </dev/null 2>/dev/null | sed -n 's/^wifi://p' | head -n 1)
    nmcli -w 12 dev connect "$device" </dev/null >/dev/null 2>&1 || sleep 2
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
