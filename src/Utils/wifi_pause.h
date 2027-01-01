#ifndef CP0_WIFI_PAUSE_H
#define CP0_WIFI_PAUSE_H

#include <sys/types.h>

// Keeps Wi-Fi off while it exists. Wi-Fi and Bluetooth share one 2.4 GHz radio,
// so network traffic delays the input of Bluetooth gamepads.
// Needs NetworkManager. Wi-Fi that was already off stays off afterwards.
class WifiPause {
public:
    explicit WifiPause(bool enabled);
    ~WifiPause();
    WifiPause(const WifiPause &) = delete;
    WifiPause &operator=(const WifiPause &) = delete;

    // Turns Wi-Fi back on if the device lost power during a game.
    static void recover();

private:
    pid_t helper_ = -1;
    int pipe_ = -1; // the helper restores Wi-Fi when this closes, even after a crash
};

#endif // CP0_WIFI_PAUSE_H
