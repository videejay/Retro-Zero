#ifndef CP0_GAMEPAD_H
#define CP0_GAMEPAD_H

#include <chrono>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <sys/types.h>
#include <utility>

#include "libretro.h"

// Reads USB/Bluetooth gamepads through evdev. Buttons are reported as bits
// indexed by RETRO_DEVICE_ID_JOYPAD_*, plus the frontend-only bits below.
class Gamepads {
public:
    // Labelled A / B of the pad, used by the menus whatever their position.
    static constexpr uint32_t Confirm = 1u << 16;
    static constexpr uint32_t Back = 1u << 17;
    static constexpr uint32_t Home = 1u << 18;

    static constexpr uint32_t bit(unsigned retro_id) { return 1u << retro_id; }

    // Forgets player assignments and opens the pads plugged in now.
    void open();
    void close();

    // Keys the user bound by hand lose their default function. Call before open().
    void set_custom_keys(std::set<uint16_t> keys) { custom_keys_ = std::move(keys); }

    // Opens pads plugged in since the last scan.
    void scan();

    // Processes queued events.
    void poll();

    // Buttons of player 0 or 1. The first pad to press A/B/X/Y/Select/Start
    // is player 0, the next one player 1.
    uint32_t buttons(unsigned player) const;

    // Buttons held on any pad.
    uint32_t held() const;

    // Buttons newly pressed on any pad since the previous call.
    uint32_t take_presses();

    // True once each time a pad asks to leave the game: Home+Start together,
    // or Home alone or Select+Start held for a second.
    bool take_exit_chord();

    // Stick position of a player, -32767..32767. index 0 = X, 1 = Y.
    int16_t stick(unsigned player, unsigned index) const;

private:
    struct Pad {
        std::map<uint16_t, uint32_t> keys; // evdev code -> button bits
        std::map<uint16_t, bool> down;
        int axis[4] {};                    // ABS_X, ABS_Y, HAT0X, HAT0Y
        int minimum[2] {};
        int maximum[2] {};
        uint32_t buttons = 0;
        uint32_t tapped = 0;               // pressed since the last poll, even if released
        int player = -1;
        bool chord = false;
        bool leaving = false;              // Home or Select+Start is held
        bool left = false;                 // and was already reported
        std::chrono::steady_clock::time_point leaving_since;
        std::string path;
    };

    void add(const std::string &path);
    void update(Pad &pad);
    void check_exit_hold(Pad &pad);
    void resync(int fd, Pad &pad);

    std::map<int, Pad> pads_; // by file descriptor
    std::map<std::string, std::pair<dev_t, time_t>> ignored_;
    std::set<uint16_t> custom_keys_;
    uint32_t presses_ = 0;
    bool exit_chord_ = false;
    int players_ = 0;
};

#endif // CP0_GAMEPAD_H
