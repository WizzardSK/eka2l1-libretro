/*
 * The libretro entry points: what the frontend asks and is told, the core
 * option, and the frontend's input turned into the phone's keys and touch
 * screen. The emulator itself is in the files beside this one.
 */

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>

#include <common/configure.h>
#include <common/fileutils.h>
#include <common/log.h>
#include <common/path.h>

#include <spdlog/sinks/base_sink.h>

#include <memory>
#include <mutex>

#include <libretro.h>
#include <libretro_state.h>
#include <drivers/graphics/backend/context_libretro.h>
#include <drivers/input/common.h>
#include <services/window/keys.h>

#include <string>

// The frontend's VFS, for content behind a URI (content.cpp)
const retro_vfs_interface *libretro_vfs = nullptr;

namespace {
    retro_environment_t env_cb = nullptr;
    retro_video_refresh_t video_cb = nullptr;
    retro_audio_sample_t audio_cb = nullptr;
    retro_audio_sample_batch_t audio_batch_cb = nullptr;
    retro_input_poll_t input_poll_cb = nullptr;
    retro_input_state_t input_state_cb = nullptr;
    retro_log_printf_t log_cb = nullptr;

    // The N-Gage screen. Symbian devices vary, and a title may turn the screen
    // round; this is what the frontend is told until the emulator has drawn a
    // frame, whose size it is told then.
    constexpr unsigned DEFAULT_WIDTH = 176;
    constexpr unsigned DEFAULT_HEIGHT = 208;

    unsigned frame_width = DEFAULT_WIDTH;
    unsigned frame_height = DEFAULT_HEIGHT;

    // The audio the core hands over each run: the driver's rate over the 60
    // runs a second the core declares
    constexpr unsigned AUDIO_FRAMES_PER_RUN = eka2l1::libretro::audio_driver_libretro::OUTPUT_RATE / 60;

    eka2l1::libretro::emulator emu;

    retro_hw_render_callback hw_render{};
    bool emulator_started = false;
    std::string content_path;

    // Everything the emulator keeps - configuration, the devices installed from
    // firmware dumps, the virtual drives - under the directory the frontend
    // hands out for exactly that.
    // The emulator's own log (LOG_INFO, LOG_ERROR...) goes nowhere until a
    // logger is set up, and standalone's writes EKA2L1.log next to the
    // executable - so a core's messages, why a package did not install among
    // them, went unseen. They go to RetroArch's log instead.
    class frontend_log_sink final : public spdlog::sinks::base_sink<std::mutex> {
    protected:
        void sink_it_(const spdlog::details::log_msg &msg) override {
            if (!log_cb)
                return;
            retro_log_level level = RETRO_LOG_DEBUG;
            switch (msg.level) {
            case spdlog::level::info:
                level = RETRO_LOG_INFO;
                break;
            case spdlog::level::warn:
                level = RETRO_LOG_WARN;
                break;
            case spdlog::level::err:
            case spdlog::level::critical:
                level = RETRO_LOG_ERROR;
                break;
            default:
                break;
            }
            log_cb(level, "%.*s\n", static_cast<int>(msg.payload.size()), msg.payload.data());
        }

        void flush_() override {}
    };

    void setup_frontend_log() {
        if (eka2l1::log::spd_logger)
            return;
        eka2l1::log::spd_logger = std::make_shared<spdlog::logger>("EKA2L1", std::make_shared<frontend_log_sink>());
        eka2l1::log::spd_logger->set_level(spdlog::level::trace);
        // Warnings and errors from everywhere; the frontend glue's own
        // messages (installing, launching) from info, as they say what
        // happened to the content
        eka2l1::log::filterings = std::make_unique<eka2l1::log_filterings>();
        eka2l1::log::filterings->reset_all(spdlog::level::warn);
        eka2l1::log::filterings->set_minimum_level(eka2l1::FRONTEND_CMDLINE, spdlog::level::info);
    }

    // Which phone key each RetroPad button presses (RetroArch issue 20357: the
    // number keys a game needs had no button, only 0, 5 and 7 did). One
    // option per button, each listing every key; the defaults are the
    // buttons the core always had.
    struct phone_key {
        const char *name;
        std::uint32_t scan_code;
    };

    const phone_key PHONE_KEYS[] = {
        { "None", 0 },
        { "OK (Middle Key)", eka2l1::epoc::std_key_device_3 },
        { "Up", eka2l1::epoc::std_key_up_arrow },
        { "Down", eka2l1::epoc::std_key_down_arrow },
        { "Left", eka2l1::epoc::std_key_left_arrow },
        { "Right", eka2l1::epoc::std_key_right_arrow },
        { "0", '0' }, { "1", '1' }, { "2", '2' }, { "3", '3' }, { "4", '4' },
        { "5", '5' }, { "6", '6' }, { "7", '7' }, { "8", '8' }, { "9", '9' },
        { "*", eka2l1::epoc::std_key_nkp_asterisk },
        { "#", eka2l1::epoc::std_key_hash },
        { "Left Soft Key", eka2l1::epoc::std_key_device_0 },
        { "Right Soft Key", eka2l1::epoc::std_key_device_1 },
        { "Menu Key", eka2l1::epoc::std_key_application_0 },
        { "Call Key (Green)", eka2l1::epoc::std_key_yes },
        { "End Key (Red)", eka2l1::epoc::std_key_no },
        { "Clear Key (C)", eka2l1::epoc::std_key_backspace }
    };

    // By RetroPad button id (B, Y, Select, Start, Up, Down, Left, Right, A,
    // X, L, R, L2, R2, L3, R3)
    constexpr unsigned PAD_KEY_BUTTONS = 16;

    struct pad_key_option {
        const char *key;
        const char *button;
        const char *default_key;
    };

    const pad_key_option PAD_KEY_OPTIONS[PAD_KEY_BUTTONS] = {
        { "eka2l1_pad_b", "B", "5" },
        { "eka2l1_pad_y", "Y", "7" },
        { "eka2l1_pad_select", "Select", "Clear Key (C)" },
        { "eka2l1_pad_start", "Start", "Call Key (Green)" },
        { "eka2l1_pad_up", "D-Pad Up", "Up" },
        { "eka2l1_pad_down", "D-Pad Down", "Down" },
        { "eka2l1_pad_left", "D-Pad Left", "Left" },
        { "eka2l1_pad_right", "D-Pad Right", "Right" },
        { "eka2l1_pad_a", "A", "OK (Middle Key)" },
        { "eka2l1_pad_x", "X", "0" },
        { "eka2l1_pad_l", "L", "Left Soft Key" },
        { "eka2l1_pad_r", "R", "Right Soft Key" },
        { "eka2l1_pad_l2", "L2", "*" },
        { "eka2l1_pad_r2", "R2", "#" },
        { "eka2l1_pad_l3", "L3", "Menu Key" },
        { "eka2l1_pad_r3", "R3", "End Key (Red)" }
    };

    // The key each button presses, as an index into PHONE_KEYS
    std::size_t pad_key[PAD_KEY_BUTTONS] = {};

    std::size_t phone_key_index(const char *name) {
        for (std::size_t i = 0; i < std::size(PHONE_KEYS); i++) {
            if (!std::strcmp(PHONE_KEYS[i].name, name))
                return i;
        }
        return 0;
    }

    // "Button B; 5|None|OK (Middle Key)|...": the default first, as the
    // frontend takes the first value for one
    const std::string &pad_key_description(const unsigned id) {
        static std::string descriptions[PAD_KEY_BUTTONS];
        std::string &d = descriptions[id];
        if (d.empty()) {
            d = std::string("Button ") + PAD_KEY_OPTIONS[id].button + "; " + PAD_KEY_OPTIONS[id].default_key;
            for (const phone_key &k : PHONE_KEYS) {
                if (std::strcmp(k.name, PAD_KEY_OPTIONS[id].default_key)) {
                    d += '|';
                    d += k.name;
                }
            }
        }
        return d;
    }

    void read_pad_key_options(retro_environment_t env) {
        for (unsigned id = 0; id < PAD_KEY_BUTTONS; id++) {
            pad_key[id] = phone_key_index(PAD_KEY_OPTIONS[id].default_key);
            retro_variable var{ PAD_KEY_OPTIONS[id].key, nullptr };
            if (env && env(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
                pad_key[id] = phone_key_index(var.value);
        }
    }

    // The device to run on, of those installed. They are only known once the
    // emulator has read its device list, so the option is published from
    // there (retro_init) and names them as the standalone's list does.
    // (a key of its own since Automatic: RetroArch had written the first
    // device, the old default, into every options file, which would have
    // kept Automatic from anyone who never chose one)
    constexpr const char *DEVICE_OPTION = "eka2l1_device_choice";

    // Touch Mapping (issue #3): pad buttons that touch a point of the screen,
    // and the left stick as a finger dragged around a point, for games played
    // by touch alone. Bind: the game gets no input; a tap picks a point, and
    // the button pressed next touches there (the left stick, moved, is
    // centred there); a button pressed with no tap first loses its point.
    // Kept per game in the save directory.
    constexpr const char *TOUCH_MAP_OPTION = "eka2l1_touch_map";
    constexpr const char *TOUCH_STICK_OPTION = "eka2l1_touch_stick_radius";
    // Issue #6
    constexpr const char *RESOLUTION_OPTION = "eka2l1_internal_resolution";
    unsigned render_scale = 1;

    std::string device_name(const eka2l1::device &dvc) {
        std::string name = dvc.model + " (" + dvc.firmware_code + ")";
        for (char &c : name) {
            // The two characters an option's value list is cut at
            if ((c == '|') || (c == ';'))
                c = ' ';
        }
        return name;
    }

    // Device is Automatic (or names no installed device)
    bool device_automatic = true;

    std::size_t choose_device(const std::vector<eka2l1::device> &devices) {
        if (!env_cb || devices.empty())
            return 0;

        // Kept: the frontend holds on to the pointers
        static std::string description;
        // Automatic (issue #4): the device the content's platform runs on,
        // picked when it is loaded (pick_device_for)
        description = "Device (Restart Required); Automatic";
        for (std::size_t i = 0; i < devices.size(); i++) {
            description += '|';
            description += device_name(devices[i]);
        }

        static retro_variable variables[5 + PAD_KEY_BUTTONS];
        variables[0] = { DEVICE_OPTION, description.c_str() };
        variables[1] = { RESOLUTION_OPTION, "Internal Resolution (Restart Required); 1x|2x|3x|4x|5x|6x" };
        variables[2] = { TOUCH_MAP_OPTION, "Touch Mapping (pad to touch screen); On|Bind|Off" };
        variables[3] = { TOUCH_STICK_OPTION, "Touch Stick Radius (% of screen height); 15|10|20|25|30|40" };
        for (unsigned id = 0; id < PAD_KEY_BUTTONS; id++)
            variables[4 + id] = { PAD_KEY_OPTIONS[id].key, pad_key_description(id).c_str() };
        variables[4 + PAD_KEY_BUTTONS] = { nullptr, nullptr };
        env_cb(RETRO_ENVIRONMENT_SET_VARIABLES, variables);

        retro_variable var{ DEVICE_OPTION, nullptr };
        device_automatic = true;
        if (env_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
            for (std::size_t i = 0; i < devices.size(); i++) {
                if (device_name(devices[i]) == var.value) {
                    device_automatic = false;
                    return i;
                }
            }
        }

        return 0;
    }

    // The phone's number keys on the keyboard (the RetroPad's buttons press
    // the keys their options name). A key is down while anything bound to it
    // is.
    struct key_binding {
        std::uint32_t scan_code;
        unsigned device;
        unsigned id;
    };

    const key_binding KEY_BINDINGS[] = {
        { '0', RETRO_DEVICE_KEYBOARD, RETROK_0 },
        { '1', RETRO_DEVICE_KEYBOARD, RETROK_1 },
        { '2', RETRO_DEVICE_KEYBOARD, RETROK_2 },
        { '3', RETRO_DEVICE_KEYBOARD, RETROK_3 },
        { '4', RETRO_DEVICE_KEYBOARD, RETROK_4 },
        { '5', RETRO_DEVICE_KEYBOARD, RETROK_5 },
        { '6', RETRO_DEVICE_KEYBOARD, RETROK_6 },
        { '7', RETRO_DEVICE_KEYBOARD, RETROK_7 },
        { '8', RETRO_DEVICE_KEYBOARD, RETROK_8 },
        { '9', RETRO_DEVICE_KEYBOARD, RETROK_9 },
        { '0', RETRO_DEVICE_KEYBOARD, RETROK_KP0 },
        { '1', RETRO_DEVICE_KEYBOARD, RETROK_KP1 },
        { '2', RETRO_DEVICE_KEYBOARD, RETROK_KP2 },
        { '3', RETRO_DEVICE_KEYBOARD, RETROK_KP3 },
        { '4', RETRO_DEVICE_KEYBOARD, RETROK_KP4 },
        { '5', RETRO_DEVICE_KEYBOARD, RETROK_KP5 },
        { '6', RETRO_DEVICE_KEYBOARD, RETROK_KP6 },
        { '7', RETRO_DEVICE_KEYBOARD, RETROK_KP7 },
        { '8', RETRO_DEVICE_KEYBOARD, RETROK_KP8 },
        { '9', RETRO_DEVICE_KEYBOARD, RETROK_KP9 },
        { eka2l1::epoc::std_key_nkp_asterisk, RETRO_DEVICE_KEYBOARD, RETROK_KP_MULTIPLY },
        { eka2l1::epoc::std_key_hash, RETRO_DEVICE_KEYBOARD, RETROK_KP_DIVIDE }
    };

    // Scan codes are below this
    constexpr std::size_t SCAN_CODES = 256;
    bool key_down[SCAN_CODES] = {};

    bool touch_down = false;
    int touch_x = 0;
    int touch_y = 0;

    void forget_touch_map();
    void set_input_descriptors();

    void release_input() {
        std::memset(key_down, 0, sizeof(key_down));
        touch_down = false;
        forget_touch_map();
    }

    void release_touch_map();

    // What the game holds - keys, the pointer, mapped touches - let go of
    void release_input_to_game() {
        for (std::size_t code = 0; code < SCAN_CODES; code++) {
            if (key_down[code]) {
                key_down[code] = false;
                emu.key(static_cast<std::uint32_t>(code), false);
            }
        }
        if (touch_down)
            emu.touch(touch_x, touch_y, eka2l1::drivers::mouse_action_release);
        touch_down = false;
        release_touch_map();
    }

    // The pointers: 0 the frontend's, 1 the stick's, 2 on the buttons'
    constexpr unsigned STICK_FINGER = 1;
    constexpr unsigned FIRST_BUTTON_FINGER = 2;
    constexpr unsigned FINGERS = 8;
    constexpr unsigned PAD_BUTTONS = 16;

    struct touch_point {
        bool set = false;
        float x = 0, y = 0;     // of the frame, 0 to 1
    };

    enum class touch_mode { on, bind, off };

    struct {
        touch_mode mode = touch_mode::on;
        float stick_radius = 0.15f;
        touch_point buttons[PAD_BUTTONS];
        touch_point stick;
        std::string file;
        bool loaded = false;

        // Down: which finger each button touches with (0: none)
        unsigned button_finger[PAD_BUTTONS] = {};
        bool stick_down = false;
        int stick_x = 0, stick_y = 0;

        // Bind mode
        bool picked = false;
        float pick_x = 0, pick_y = 0;
        bool bind_buttons_down[PAD_BUTTONS] = {};
        bool bind_stick_moved = false;
        bool bind_pointer_down = false;
    } touch_map;

    const char *const PAD_BUTTON_NAMES[PAD_BUTTONS] = {
        "B", "Y", "Select", "Start", "Up", "Down", "Left", "Right",
        "A", "X", "L", "R", "L2", "R2", "L3", "R3"
    };

    void notify(const std::string &text) {
        if (!env_cb)
            return;
        retro_message msg{ text.c_str(), 180 };
        env_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &msg);
    }

    std::string touch_map_file() {
        const char *save_dir = nullptr;
        if (!env_cb || !env_cb(RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY, &save_dir) || !save_dir)
            return {};
        std::string name = content_path;
        const std::size_t slash = name.find_last_of("/\\");
        if (slash != std::string::npos)
            name = name.substr(slash + 1);
        const std::size_t dot = name.find_last_of('.');
        if (dot != std::string::npos && dot != 0)
            name = name.substr(0, dot);
        return std::string(save_dir) + "/eka2l1/touch/" + name + ".txt";
    }

    // Lines "button <RetroPad id> <x> <y>" and "stick <x> <y>"
    void load_touch_map() {
        touch_map.loaded = true;
        touch_map.file = touch_map_file();
        for (touch_point &p : touch_map.buttons)
            p = {};
        touch_map.stick = {};
        if (touch_map.file.empty())
            return;
        std::ifstream in(touch_map.file);
        std::string line;
        while (std::getline(in, line)) {
            std::istringstream words(line);
            std::string what;
            words >> what;
            touch_point p;
            if (what == "button") {
                unsigned id = PAD_BUTTONS;
                if ((words >> id >> p.x >> p.y) && (id < PAD_BUTTONS)) {
                    p.set = true;
                    touch_map.buttons[id] = p;
                }
            } else if ((what == "stick") && (words >> p.x >> p.y)) {
                p.set = true;
                touch_map.stick = p;
            }
        }
    }

    void save_touch_map() {
        if (touch_map.file.empty())
            return;
        eka2l1::common::create_directories(eka2l1::host_path{ eka2l1::file_directory(touch_map.file) });
        std::ofstream out(touch_map.file, std::ios::trunc);
        for (unsigned id = 0; id < PAD_BUTTONS; id++) {
            if (touch_map.buttons[id].set)
                out << "button " << id << ' ' << touch_map.buttons[id].x << ' ' << touch_map.buttons[id].y << '\n';
        }
        if (touch_map.stick.set)
            out << "stick " << touch_map.stick.x << ' ' << touch_map.stick.y << '\n';
    }

    void read_touch_options() {
        if (!env_cb)
            return;
        retro_variable var{ TOUCH_MAP_OPTION, nullptr };
        if (env_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value) {
            const touch_mode mode = !std::strcmp(var.value, "Bind") ? touch_mode::bind : !std::strcmp(var.value, "Off") ? touch_mode::off : touch_mode::on;
            if ((mode == touch_mode::bind) && (touch_map.mode != touch_mode::bind))
                notify("Touch Mapping: tap a point, then press a button or move the left stick. A button pressed without a tap loses its point.");
            touch_map.mode = mode;
        }
        var = { TOUCH_STICK_OPTION, nullptr };
        if (env_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
            touch_map.stick_radius = static_cast<float>(std::atoi(var.value)) / 100.0f;
    }

    // The emulator is gone or another game comes: nothing is held, and the
    // map is read again
    void forget_touch_map() {
        for (unsigned &finger : touch_map.button_finger)
            finger = 0;
        touch_map.stick_down = false;
        touch_map.loaded = false;
    }

    int frame_x(const float x) { return static_cast<int>(std::lround(x * static_cast<float>(frame_width))); }
    int frame_y(const float y) { return static_cast<int>(std::lround(y * static_cast<float>(frame_height))); }

    void release_touch_map() {
        for (unsigned id = 0; id < PAD_BUTTONS; id++) {
            if (touch_map.button_finger[id]) {
                const touch_point &p = touch_map.buttons[id];
                emu.touch(frame_x(p.x), frame_y(p.y), eka2l1::drivers::mouse_action_release, touch_map.button_finger[id]);
                touch_map.button_finger[id] = 0;
            }
        }
        if (touch_map.stick_down) {
            emu.touch(touch_map.stick_x, touch_map.stick_y, eka2l1::drivers::mouse_action_release, STICK_FINGER);
            touch_map.stick_down = false;
        }
    }

    float stick_axis(const unsigned axis) {
        return static_cast<float>(input_state_cb(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, axis)) / 32768.0f;
    }

    // Bind mode: nothing reaches the game
    void bind_touch_map(const bool tapped, const int tap_x, const int tap_y) {
        if (tapped) {
            touch_map.picked = true;
            touch_map.pick_x = static_cast<float>(tap_x) / static_cast<float>(frame_width);
            touch_map.pick_y = static_cast<float>(tap_y) / static_cast<float>(frame_height);
        }
        for (unsigned id = 0; id < PAD_BUTTONS; id++) {
            const bool down = input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, id) != 0;
            if (down && !touch_map.bind_buttons_down[id]) {
                touch_point &p = touch_map.buttons[id];
                if (touch_map.picked) {
                    p = { true, touch_map.pick_x, touch_map.pick_y };
                    notify(std::string("Touch Mapping: ") + PAD_BUTTON_NAMES[id] + " touches the point tapped");
                } else if (p.set) {
                    p = {};
                    notify(std::string("Touch Mapping: ") + PAD_BUTTON_NAMES[id] + " is a key again");
                }
                touch_map.picked = false;
                save_touch_map();
            }
            touch_map.bind_buttons_down[id] = down;
        }
        const float sx = stick_axis(RETRO_DEVICE_ID_ANALOG_X), sy = stick_axis(RETRO_DEVICE_ID_ANALOG_Y);
        const bool moved = std::hypot(sx, sy) > 0.5f;
        if (moved && !touch_map.bind_stick_moved) {
            if (touch_map.picked) {
                touch_map.stick = { true, touch_map.pick_x, touch_map.pick_y };
                notify("Touch Mapping: the left stick drags a finger around the point tapped");
            } else if (touch_map.stick.set) {
                touch_map.stick = {};
                notify("Touch Mapping: the left stick does nothing again");
            }
            touch_map.picked = false;
            save_touch_map();
        }
        touch_map.bind_stick_moved = moved;
    }

    // Returns which RetroPad buttons touch, so they are no key
    std::uint32_t play_touch_map() {
        std::uint32_t touching = 0;
        unsigned used = 0;
        for (unsigned id = 0; id < PAD_BUTTONS; id++) {
            if (touch_map.button_finger[id])
                used |= 1u << touch_map.button_finger[id];
        }
        for (unsigned id = 0; id < PAD_BUTTONS; id++) {
            const touch_point &p = touch_map.buttons[id];
            if (!p.set)
                continue;
            touching |= 1u << id;
            const bool down = input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, id) != 0;
            unsigned &finger = touch_map.button_finger[id];
            if (down && !finger) {
                for (unsigned f = FIRST_BUTTON_FINGER; f < FINGERS; f++) {
                    if (!(used & (1u << f))) {
                        finger = f;
                        used |= 1u << f;
                        emu.touch(frame_x(p.x), frame_y(p.y), eka2l1::drivers::mouse_action_press, finger);
                        break;
                    }
                }
            } else if (!down && finger) {
                emu.touch(frame_x(p.x), frame_y(p.y), eka2l1::drivers::mouse_action_release, finger);
                used &= ~(1u << finger);
                finger = 0;
            }
        }

        if (touch_map.stick.set) {
            const float sx = stick_axis(RETRO_DEVICE_ID_ANALOG_X), sy = stick_axis(RETRO_DEVICE_ID_ANALOG_Y);
            const float length = std::hypot(sx, sy);
            const int cx = frame_x(touch_map.stick.x), cy = frame_y(touch_map.stick.y);
            if (length > 0.2f) {
                // From the dead zone's edge out to the full radius
                const float scale = std::min(1.0f, (length - 0.2f) / 0.8f) * touch_map.stick_radius * static_cast<float>(frame_height) / length;
                const int x = std::clamp(cx + static_cast<int>(std::lround(sx * scale)), 0, static_cast<int>(frame_width) - 1);
                const int y = std::clamp(cy + static_cast<int>(std::lround(sy * scale)), 0, static_cast<int>(frame_height) - 1);
                if (!touch_map.stick_down) {
                    // Down at the centre first, where the game's pad takes it
                    emu.touch(cx, cy, eka2l1::drivers::mouse_action_press, STICK_FINGER);
                    touch_map.stick_down = true;
                    touch_map.stick_x = cx;
                    touch_map.stick_y = cy;
                } else if ((x != touch_map.stick_x) || (y != touch_map.stick_y)) {
                    emu.touch(x, y, eka2l1::drivers::mouse_action_repeat, STICK_FINGER);
                    touch_map.stick_x = x;
                    touch_map.stick_y = y;
                }
            } else if (touch_map.stick_down) {
                emu.touch(touch_map.stick_x, touch_map.stick_y, eka2l1::drivers::mouse_action_release, STICK_FINGER);
                touch_map.stick_down = false;
            }
        }
        return touching;
    }

    void update_input() {
        if (!input_state_cb)
            return;

        bool updated = false;
        if (!touch_map.loaded || (env_cb && env_cb(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &updated) && updated)) {
            const touch_mode was = touch_map.mode;
            read_touch_options();
            read_pad_key_options(env_cb);
            set_input_descriptors();
            if (!touch_map.loaded)
                load_touch_map();
            if ((touch_map.mode == touch_mode::bind) && (was != touch_mode::bind)) {
                // Whatever the game holds is let go of, and it gets nothing
                // until the mapping is done
                release_input_to_game();
                touch_map.picked = false;
                touch_map.bind_pointer_down = true;     // no tap from a held pointer
                for (unsigned id = 0; id < PAD_BUTTONS; id++)
                    touch_map.bind_buttons_down[id] = true;
                touch_map.bind_stick_moved = true;
            } else if (touch_map.mode != was) {
                release_touch_map();
            }
        }

        // The frontend's pointer, in pixels of the frame
        const bool pressed = input_state_cb(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_PRESSED) != 0;
        int x = touch_x, y = touch_y;
        if (pressed) {
            const int raw_x = input_state_cb(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_X);
            const int raw_y = input_state_cb(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_Y);
            x = (raw_x + 0x7fff) * static_cast<int>(frame_width) / 0xffff;
            y = (raw_y + 0x7fff) * static_cast<int>(frame_height) / 0xffff;
        }

        if (touch_map.mode == touch_mode::bind) {
            bind_touch_map(pressed && !touch_map.bind_pointer_down, x, y);
            touch_map.bind_pointer_down = pressed;
            return;
        }

        const std::uint32_t touching = (touch_map.mode == touch_mode::on) ? play_touch_map() : 0;

        bool now_down[SCAN_CODES] = {};
        for (unsigned id = 0; id < PAD_KEY_BUTTONS; id++) {
            const std::uint32_t code = PHONE_KEYS[pad_key[id]].scan_code;
            if (!code || (touching & (1u << id)))
                continue;
            if (input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, id))
                now_down[code] = true;
        }
        for (const key_binding &binding : KEY_BINDINGS) {
            if (input_state_cb(0, binding.device, 0, binding.id))
                now_down[binding.scan_code] = true;
        }

        for (std::size_t code = 0; code < SCAN_CODES; code++) {
            if (now_down[code] != key_down[code]) {
                key_down[code] = now_down[code];
                emu.key(static_cast<std::uint32_t>(code), now_down[code]);
            }
        }

        // The touch screen: the frontend's pointer, which is its mouse and
        // its touch screen both, over the picture
        if (pressed) {
            if (!touch_down) {
                emu.touch(x, y, eka2l1::drivers::mouse_action_press);
            } else if ((x != touch_x) || (y != touch_y)) {
                emu.touch(x, y, eka2l1::drivers::mouse_action_repeat);
            }

            touch_x = x;
            touch_y = y;
        } else if (touch_down) {
            emu.touch(touch_x, touch_y, eka2l1::drivers::mouse_action_release);
        }
        touch_down = pressed;
    }

    // Named after the keys the buttons press
    void set_input_descriptors() {
        static retro_input_descriptor descriptors[PAD_KEY_BUTTONS + 3];
        unsigned n = 0;
        for (unsigned id = 0; id < PAD_KEY_BUTTONS; id++) {
            if (PHONE_KEYS[pad_key[id]].scan_code)
                descriptors[n++] = { 0, RETRO_DEVICE_JOYPAD, 0, id, PHONE_KEYS[pad_key[id]].name };
        }
        descriptors[n++] = { 0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X, "Touch Stick X (Touch Mapping)" };
        descriptors[n++] = { 0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_Y, "Touch Stick Y (Touch Mapping)" };
        descriptors[n] = { 0, 0, 0, 0, nullptr };
        if (env_cb)
            env_cb(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, descriptors);
    }

    std::string data_root() {
        const char *system_dir = nullptr;
        if (env_cb && env_cb(RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY, &system_dir) && system_dir)
            return std::string(system_dir) + "/eka2l1";
        return "eka2l1";
    }
}

extern "C" {

RETRO_API void retro_set_environment(retro_environment_t cb) {
    env_cb = cb;

    // A title is required: with none there is nothing to show, and EKA2L1 has
    // no application menu of its own to fall back on - drivers::ui is a bridge
    // for the dialogs Symbian asks for, not a launcher. Every frontend has a
    // file browser, and it is a better one than a core could draw.
    bool no_content = false;
    cb(RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME, &no_content);

    retro_log_callback log{};
    if (cb(RETRO_ENVIRONMENT_GET_LOG_INTERFACE, &log))
        log_cb = log.log;

    // Content behind a URI (saf://, Android's Play Store RetroArch) is read
    // through the frontend; v1 (open/read/size/close) is all content.cpp uses
    retro_vfs_interface_info vfs{ 1, nullptr };
    if (cb(RETRO_ENVIRONMENT_GET_VFS_INTERFACE, &vfs) && vfs.iface)
        libretro_vfs = vfs.iface;
}

RETRO_API void retro_set_video_refresh(retro_video_refresh_t cb) { video_cb = cb; }
RETRO_API void retro_set_audio_sample(retro_audio_sample_t cb) { audio_cb = cb; }
RETRO_API void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) { audio_batch_cb = cb; }
RETRO_API void retro_set_input_poll(retro_input_poll_t cb) { input_poll_cb = cb; }
RETRO_API void retro_set_input_state(retro_input_state_t cb) { input_state_cb = cb; }

RETRO_API void retro_init(void) {
    setup_frontend_log();

    if (log_cb)
        log_cb(RETRO_LOG_INFO, "EKA2L1 " CURRENT_EKA2L1_VERSION_STRING " libretro core\n");

    const std::string root = data_root();
    emu.choose_device = choose_device;
    emu.bring_up(root);

    emu.install_device_if_needed(root + "/firmware");

    const std::size_t devices = emu.device_count();
    if (log_cb) {
        log_cb(RETRO_LOG_INFO, "Data directory: %s\n", root.c_str());
        log_cb(RETRO_LOG_INFO, "Devices installed: %zu\n", devices);

        // Worth saying plainly rather than failing obscurely later: a Symbian
        // title runs on a device built from a firmware dump, and without one
        // there is nothing for the emulator to start.
        if (devices == 0)
            log_cb(RETRO_LOG_WARN, "No device installed. Put a firmware dump in %s/firmware and load content again.\n", root.c_str());
    }
}

RETRO_API void retro_deinit(void) {
    emu.shut_down();
}

RETRO_API unsigned retro_api_version(void) { return RETRO_API_VERSION; }

RETRO_API void retro_get_system_info(struct retro_system_info *info) {
    std::memset(info, 0, sizeof(*info));
    info->library_name = "EKA2L1";
    info->library_version = CURRENT_EKA2L1_VERSION_STRING " " EKA2L1_UPSTREAM_COMMIT;
    // A package to install and launch, or a shortcut naming what is already
    // installed - see CONTENT_MODEL.md.
    info->valid_extensions = "sis|sisx|n-gage|eka2l1|zip|7z|rar";
    info->need_fullpath = true;
    info->block_extract = true;
}

RETRO_API void retro_get_system_av_info(struct retro_system_av_info *info) {
    std::memset(info, 0, sizeof(*info));
    info->geometry.base_width = frame_width;
    info->geometry.base_height = frame_height;
    // The frontend's framebuffer is made this large once; the phone's screen,
    // whichever way up, is drawn into a corner of it
    info->geometry.max_width = eka2l1::libretro::emulator::max_frame_size(render_scale);
    info->geometry.max_height = eka2l1::libretro::emulator::max_frame_size(render_scale);
    info->geometry.aspect_ratio = static_cast<float>(frame_width) / static_cast<float>(frame_height);
    info->timing.fps = 60.0;
    info->timing.sample_rate = static_cast<double>(eka2l1::libretro::audio_driver_libretro::OUTPUT_RATE);
}

RETRO_API void retro_set_controller_port_device(unsigned, unsigned) {}

RETRO_API void retro_reset(void) {}

RETRO_API void retro_run(void) {
    if (input_poll_cb)
        input_poll_cb();

    // Exactly one frame of audio a run - 44100 / 60 - whatever the emulator
    // is doing: the frontend paces itself on it
    static std::int16_t audio_frame[AUDIO_FRAMES_PER_RUN * 2];

    if (!emulator_started) {
        // Nothing is running: hand the frontend a repeat so it has something
        // to pace on rather than a stall.
        if (video_cb)
            video_cb(nullptr, frame_width, frame_height, 0);
        if (audio_batch_cb) {
            std::memset(audio_frame, 0, sizeof(audio_frame));
            audio_batch_cb(audio_frame, AUDIO_FRAMES_PER_RUN);
        }
        return;
    }

    // The Symbian OS is not frame-stepped; this runs its graphics, on the
    // thread the frontend's context is current on, until it presents a frame.
    // A title that draws nothing still returns - the frontend then repeats the
    // last frame, which is better than a frozen frontend.
    update_input();

    const bool got_frame = emu.run_frame();

    // The size of the screen as the emulator drew it: another device, or a
    // title that turned the screen round
    unsigned width = 0, height = 0;
    if (got_frame && emu.frame_size(width, height) && ((width != frame_width) || (height != frame_height))) {
        frame_width = width;
        frame_height = height;

        retro_game_geometry geometry{};
        geometry.base_width = frame_width;
        geometry.base_height = frame_height;
        geometry.max_width = eka2l1::libretro::emulator::max_frame_size(render_scale);
        geometry.max_height = eka2l1::libretro::emulator::max_frame_size(render_scale);
        geometry.aspect_ratio = static_cast<float>(frame_width) / static_cast<float>(frame_height);
        if (env_cb)
            env_cb(RETRO_ENVIRONMENT_SET_GEOMETRY, &geometry);
    }

    if (video_cb)
        video_cb(got_frame ? RETRO_HW_FRAME_BUFFER_VALID : nullptr, frame_width, frame_height, 0);

    if (audio_batch_cb) {
        emu.mix_audio(audio_frame, AUDIO_FRAMES_PER_RUN);
        audio_batch_cb(audio_frame, AUDIO_FRAMES_PER_RUN);
    }
}

namespace {
    // The frontend's context exists from here until context_destroy, and this
    // is the thread it is current on - so this is where the emulator's
    // graphics driver is made, and its OS thread started, and where they have
    // to stop.
    void context_reset() {
        if (log_cb)
            log_cb(RETRO_LOG_INFO, "Frontend GL context ready\n");

        if (emu.device_count() == 0) {
            // Refused rather than half-started: without a device there is
            // nothing to run, and saying so once is kinder than a black screen.
            if (log_cb)
                log_cb(RETRO_LOG_ERROR, "No device installed - not starting the emulator.\n");
            return;
        }

        eka2l1::drivers::graphics::gl_context_libretro::set_proc_address_getter(hw_render.get_proc_address);

        if (device_automatic)
            emu.pick_device_for(content_path);

        // Loaded by the emulator's OS thread, once the system is up
        emu.queue_content(content_path);

        emulator_started = emu.start([]() -> unsigned int {
            // Per frame, never cached: the frontend is entitled to hand over a
            // different framebuffer each time.
            return static_cast<unsigned int>(hw_render.get_current_framebuffer());
        });

    }

    void context_destroy() {
        emu.shut_down();
        emulator_started = false;
        release_input();
    }
}

RETRO_API bool retro_load_game(const struct retro_game_info *game) {
    // Which context to ask for: a phone has GLES, a desktop has both and the
    // emulator's GL backend detects what it got either way.
#ifdef ANDROID
    hw_render.context_type = RETRO_HW_CONTEXT_OPENGLES3;
#else
    hw_render.context_type = RETRO_HW_CONTEXT_OPENGL_CORE;
    hw_render.version_major = 3;
    hw_render.version_minor = 3;
#endif
    hw_render.context_reset = context_reset;
    hw_render.context_destroy = context_destroy;
    hw_render.depth = true;
    hw_render.bottom_left_origin = true;
    hw_render.cache_context = false;

    if (!env_cb || !env_cb(RETRO_ENVIRONMENT_SET_HW_RENDER, &hw_render)) {
        if (log_cb)
            log_cb(RETRO_LOG_ERROR, "The frontend cannot provide an OpenGL context; this core needs one.\n");
        return false;
    }

    // The title is remembered rather than started: the emulator itself comes up
    // in context_reset, when there is a context to render into.
    if (!game || !game->path) {
        return false;
    }

    // Read once: the frontend's framebuffer is sized for it below
    render_scale = 1;
    retro_variable var{ RESOLUTION_OPTION, nullptr };
    if (env_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &var) && var.value)
        render_scale = std::clamp(std::atoi(var.value), 1, 6);
    emu.set_render_scale(render_scale);

    content_path = game->path;
    frame_width = DEFAULT_WIDTH;
    frame_height = DEFAULT_HEIGHT;
    release_input();
    read_pad_key_options(env_cb);
    set_input_descriptors();
    return true;
}

RETRO_API bool retro_load_game_special(unsigned, const struct retro_game_info *, size_t) { return false; }

RETRO_API void retro_unload_game(void) {
    emu.shut_down();
    emulator_started = false;
    release_input();
}

RETRO_API unsigned retro_get_region(void) { return RETRO_REGION_NTSC; }

RETRO_API size_t retro_serialize_size(void) { return 0; }
RETRO_API bool retro_serialize(void *, size_t) { return false; }
RETRO_API bool retro_unserialize(const void *, size_t) { return false; }

RETRO_API void retro_cheat_reset(void) {}
RETRO_API void retro_cheat_set(unsigned, bool, const char *) {}

RETRO_API void *retro_get_memory_data(unsigned) { return nullptr; }
RETRO_API size_t retro_get_memory_size(unsigned) { return 0; }

} // extern "C"
