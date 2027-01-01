#include "gamepad.h"

#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <iostream>

namespace {

constexpr uint32_t A = Gamepads::bit(RETRO_DEVICE_ID_JOYPAD_A);
constexpr uint32_t B = Gamepads::bit(RETRO_DEVICE_ID_JOYPAD_B);
constexpr uint32_t X = Gamepads::bit(RETRO_DEVICE_ID_JOYPAD_X);
constexpr uint32_t Y = Gamepads::bit(RETRO_DEVICE_ID_JOYPAD_Y);
constexpr uint32_t L = Gamepads::bit(RETRO_DEVICE_ID_JOYPAD_L);
constexpr uint32_t R = Gamepads::bit(RETRO_DEVICE_ID_JOYPAD_R);
constexpr uint32_t L2 = Gamepads::bit(RETRO_DEVICE_ID_JOYPAD_L2);
constexpr uint32_t R2 = Gamepads::bit(RETRO_DEVICE_ID_JOYPAD_R2);
constexpr uint32_t Select = Gamepads::bit(RETRO_DEVICE_ID_JOYPAD_SELECT);
constexpr uint32_t Start = Gamepads::bit(RETRO_DEVICE_ID_JOYPAD_START);
constexpr uint32_t Up = Gamepads::bit(RETRO_DEVICE_ID_JOYPAD_UP);
constexpr uint32_t Down = Gamepads::bit(RETRO_DEVICE_ID_JOYPAD_DOWN);
constexpr uint32_t Left = Gamepads::bit(RETRO_DEVICE_ID_JOYPAD_LEFT);
constexpr uint32_t Right = Gamepads::bit(RETRO_DEVICE_ID_JOYPAD_RIGHT);
constexpr uint32_t Confirm = Gamepads::Confirm;
constexpr uint32_t Back = Gamepads::Back;
constexpr uint32_t Home = Gamepads::Home;

bool has_bit(const unsigned char *bits, unsigned code)
{
    return bits[code / 8] & (1u << (code % 8));
}

// Libretro names buttons by SNES position: A right, B bottom, X top, Y left.
std::map<uint16_t, uint32_t> layout(const input_id &id, const std::string &name,
                                    bool numbered)
{
    std::map<uint16_t, uint32_t> keys;
    if (id.vendor == 0x2563 && id.product == 0x0575) { // SHANWAN SUBOR
        keys = {{BTN_C, A | Confirm}, {BTN_EAST, B | Back}, {BTN_NORTH, X},
                {BTN_SOUTH, Y}, {BTN_WEST, L}, {BTN_Z, R}, {BTN_TL, L2},
                {BTN_TR, R2}, {BTN_TL2, Select}, {BTN_TR2, Start}};
    } else if (id.vendor == 0x2dc8 && (id.product == 0x6100 || id.product == 0x6101)) {
        // 8BitDo SF30 Pro / SN30 Pro over Bluetooth: Nintendo labels, buttons by number
        keys = {{BTN_SOUTH, A | Confirm}, {BTN_EAST, B | Back}, {BTN_NORTH, X},
                {BTN_WEST, Y}, {BTN_TL, L}, {BTN_TR, R}, {BTN_TL2, L2}, {BTN_TR2, R2},
                {BTN_SELECT, Select}, {BTN_START, Start}, {BTN_C, Home}};
    } else if (numbered) { // plain joystick: buttons 1..10
        keys = {{BTN_TRIGGER, X}, {BTN_THUMB, A | Confirm}, {BTN_THUMB2, B | Back},
                {BTN_TOP, Y}, {BTN_TOP2, L}, {BTN_PINKIE, R}, {BTN_BASE, L2},
                {BTN_BASE2, R2}, {BTN_BASE3, Select}, {BTN_BASE4, Start}};
    } else {
        if (name.find("BEITONG") != std::string::npos &&
            name.find("NS") != std::string::npos) { // Nintendo labels
            keys = {{BTN_EAST, A | Confirm}, {BTN_SOUTH, B | Back},
                    {BTN_NORTH, X}, {BTN_WEST, Y}};
        } else { // Xbox labels: A bottom, B right, X left, Y top
            keys = {{BTN_SOUTH, B | Confirm}, {BTN_EAST, A | Back},
                    {BTN_X, Y}, {BTN_Y, X}};
        }
        keys.insert({{BTN_TL, L}, {BTN_TR, R}, {BTN_TL2, L2}, {BTN_TR2, R2},
                     {BTN_SELECT, Select}, {BTN_START, Start}});
    }
    keys.insert({{BTN_MODE, Home}, {BTN_DPAD_UP, Up}, {BTN_DPAD_DOWN, Down},
                 {BTN_DPAD_LEFT, Left}, {BTN_DPAD_RIGHT, Right}});
    return keys;
}

// The middle half of a stick's range is the dead zone.
int direction(int value, int minimum, int maximum)
{
    if (maximum <= minimum) return 0;
    const int quarter = (maximum - minimum) / 4;
    if (value < minimum + quarter) return -1;
    if (value > maximum - quarter) return 1;
    return 0;
}

constexpr auto kExitHold = std::chrono::seconds(1);

constexpr uint16_t kAxes[4] = {ABS_X, ABS_Y, ABS_HAT0X, ABS_HAT0Y};

} // namespace

void Gamepads::open()
{
    close();
    scan();
}

void Gamepads::close()
{
    for (const auto &entry : pads_) ::close(entry.first);
    pads_.clear();
    ignored_.clear();
    presses_ = 0;
    exit_chord_ = false;
    players_ = 0;
}

void Gamepads::scan()
{
    for (int i = 0; i < 32; ++i) {
        const std::string path = "/dev/input/event" + std::to_string(i);
        struct stat st {};
        if (stat(path.c_str(), &st) != 0) continue;
        bool open = false;
        for (const auto &entry : pads_) open = open || entry.second.path == path;
        if (open) continue;
        // Closing an evdev node takes milliseconds: probe other devices once.
        const auto key = std::make_pair(st.st_rdev, st.st_ctime);
        const auto seen = ignored_.find(path);
        if (seen != ignored_.end() && seen->second == key) continue;
        add(path);
        bool added = false;
        for (const auto &entry : pads_) added = added || entry.second.path == path;
        if (!added) ignored_[path] = key;
    }
}

void Gamepads::add(const std::string &path)
{
    const int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return;

    unsigned char keys[KEY_MAX / 8 + 1] {};
    unsigned char abs[ABS_MAX / 8 + 1] {};
    input_id id {};
    char name[128] {};
    ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keys)), keys);
    ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(abs)), abs);
    ioctl(fd, EVIOCGID, &id);
    ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name);

    bool gamepad = false;
    for (unsigned code = BTN_SOUTH; code <= BTN_THUMBR; ++code) {
        gamepad = gamepad || has_bit(keys, code);
    }
    const bool numbered = !gamepad && has_bit(keys, BTN_TRIGGER);
    if ((!gamepad && !numbered) || (!has_bit(abs, ABS_X) && !has_bit(abs, ABS_HAT0X))) {
        ::close(fd);
        return;
    }

    Pad pad;
    pad.path = path;
    pad.keys = layout(id, name, numbered);
    for (const uint16_t code : custom_keys_) pad.keys.erase(code);
    for (int axis = 0; axis < 2; ++axis) {
        input_absinfo info {};
        if (ioctl(fd, EVIOCGABS(kAxes[axis]), &info) == 0) {
            pad.minimum[axis] = info.minimum;
            pad.maximum[axis] = info.maximum;
        }
    }
    resync(fd, pad);
    pads_[fd] = pad;
    std::cout << "gamepad: " << name << " (" << path << ")\n";
}

// Reads the current state; buttons already held do not count as presses.
void Gamepads::resync(int fd, Pad &pad)
{
    unsigned char keys[KEY_MAX / 8 + 1] {};
    pad.down.clear();
    if (ioctl(fd, EVIOCGKEY(sizeof(keys)), keys) >= 0) {
        for (const auto &entry : pad.keys) pad.down[entry.first] = has_bit(keys, entry.first);
    }
    for (int axis = 0; axis < 4; ++axis) {
        input_absinfo info {};
        pad.axis[axis] = ioctl(fd, EVIOCGABS(kAxes[axis]), &info) == 0 ? info.value : 0;
    }
    pad.buttons = 0;
    const uint32_t presses = presses_;
    const int player = pad.player;
    const int players = players_;
    update(pad);
    presses_ = presses;
    pad.tapped = 0;
    pad.player = player;
    players_ = players;
}

void Gamepads::update(Pad &pad)
{
    uint32_t buttons = 0;
    for (const auto &entry : pad.keys) {
        const auto down = pad.down.find(entry.first);
        if (down != pad.down.end() && down->second) buttons |= entry.second;
    }
    int x = (pad.axis[2] > 0) - (pad.axis[2] < 0);
    int y = (pad.axis[3] > 0) - (pad.axis[3] < 0);
    // The hat wins over the stick, so stick drift cannot make a diagonal.
    if (!x && !y) {
        x = direction(pad.axis[0], pad.minimum[0], pad.maximum[0]);
        y = direction(pad.axis[1], pad.minimum[1], pad.maximum[1]);
    }
    if (x) buttons |= x < 0 ? Left : Right;
    if (y) buttons |= y < 0 ? Up : Down;

    const uint32_t pressed = buttons & ~pad.buttons;
    pad.buttons = buttons;
    presses_ |= pressed;
    pad.tapped |= pressed;

    if (pad.player < 0 && players_ < 2 && (pressed & (A | B | X | Y | Select | Start))) {
        pad.player = players_++;
    }
    const bool chord = (buttons & Home) && (buttons & Start);
    if (chord && !pad.chord) {
        exit_chord_ = true;
        pad.left = true;
    }
    pad.chord = chord;
}

void Gamepads::check_exit_hold(Pad &pad)
{
    const bool leaving = (pad.buttons & Home) ||
                         ((pad.buttons & Select) && (pad.buttons & Start));
    const auto now = std::chrono::steady_clock::now();
    if (!leaving) {
        pad.left = false;
    } else if (!pad.leaving) {
        pad.leaving_since = now;
    } else if (!pad.left && now - pad.leaving_since >= kExitHold) {
        pad.left = true;
        exit_chord_ = true;
    }
    pad.leaving = leaving;
}

void Gamepads::poll()
{
    for (auto it = pads_.begin(); it != pads_.end();) {
        const int fd = it->first;
        Pad &pad = it->second;
        pad.tapped = 0;
        input_event event {};
        ssize_t bytes;
        while ((bytes = read(fd, &event, sizeof(event))) == sizeof(event)) {
            if (event.type == EV_SYN && event.code == SYN_DROPPED) {
                resync(fd, pad);
            } else if (event.type == EV_KEY) {
                if (!pad.keys.count(event.code)) continue;
                pad.down[event.code] = event.value != 0;
                update(pad);
            } else if (event.type == EV_ABS) {
                for (int axis = 0; axis < 4; ++axis) {
                    if (event.code == kAxes[axis]) pad.axis[axis] = event.value;
                }
                update(pad);
            }
        }
        if (bytes == 0 || (bytes < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
            ::close(fd);
            it = pads_.erase(it);
        } else {
            check_exit_hold(pad);
            ++it;
        }
    }
}

uint32_t Gamepads::buttons(unsigned player) const
{
    for (const auto &entry : pads_) {
        if (entry.second.player == static_cast<int>(player)) {
            return entry.second.buttons | entry.second.tapped;
        }
    }
    return 0;
}

uint32_t Gamepads::held() const
{
    uint32_t buttons = 0;
    for (const auto &entry : pads_) buttons |= entry.second.buttons;
    return buttons;
}

uint32_t Gamepads::take_presses()
{
    const uint32_t presses = presses_;
    presses_ = 0;
    return presses;
}

bool Gamepads::take_exit_chord()
{
    const bool chord = exit_chord_;
    exit_chord_ = false;
    return chord;
}

int16_t Gamepads::stick(unsigned player, unsigned index) const
{
    if (index > 1) return 0;
    for (const auto &entry : pads_) {
        const Pad &pad = entry.second;
        if (pad.player != static_cast<int>(player)) continue;
        const int range = pad.maximum[index] - pad.minimum[index];
        if (range <= 0) return 0;
        const double value = 2.0 * (pad.axis[index] - pad.minimum[index]) / range - 1.0;
        if (value > -0.15 && value < 0.15) return 0;
        return static_cast<int16_t>(value * 32767);
    }
    return 0;
}
