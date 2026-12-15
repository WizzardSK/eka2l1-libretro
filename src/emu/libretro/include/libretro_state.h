// Copyright (c) 2026 EKA2L1 Team.
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <config/app_settings.h>
#include <config/config.h>
#include <drivers/graphics/backend/emu_window_libretro.h>
#include <drivers/graphics/graphics.h>
#include <drivers/input/common.h>
#include <libretro_audio.h>
#include <system/devices.h>
#include <system/epoc.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace eka2l1 {
    class window_server;

    namespace epoc {
        struct screen;
    }
}

namespace eka2l1::libretro {
    // The emulator, as a core sees it.
    //
    // The android and qt frontends keep the same handful of objects; this is
    // that, minus everything a core does not own. There is no window here yet
    // and no threads: bringing the emulator up and finding out whether it has a
    // device to run on comes first, because without one there is nothing to
    // start.
    struct emulator {
        std::unique_ptr<eka2l1::system> symsys;
        std::unique_ptr<config::app_settings> app_settings;
        config::state conf;

        // Everything the emulator writes - configuration, installed devices,
        // the virtual drives - lives under one directory the frontend gives
        // us. Nothing is written beside the core or the content.
        bool bring_up(const std::string &data_root);

        // Which of the installed devices to run on: asked once, in bring_up,
        // with the devices there are. The frontend glue answers from a core
        // option; with nothing set it is the first one.
        std::function<std::size_t(const std::vector<device> &)> choose_device;

        // How many devices are installed. A Symbian title runs on a device
        // built from a firmware dump, so zero means there is nothing to run,
        // however good the rest of the core is.
        std::size_t device_count() const;

        // Install a device from a firmware dump if none is installed and one is
        // lying in the directory the core looks in. A core cannot run an
        // installation wizard; this is the whole of what it can do instead.
        bool install_device_if_needed(const std::string &firmware_dir);

        // A title: a package to install and launch, or a shortcut naming
        // something already installed. See CONTENT_MODEL.md for why those two
        // and not a path to "the game".
        bool load_content(const std::string &path);

        // Device Automatic (issue #4): switches to the installed device the
        // content's platform runs on - an N-Gage 1.0 game card or an old SIS
        // (Symbian 6 to 8, EKA1) to an EKA1 device, the N-Gage first; an
        // N-Gage 2.0 game or a SISX (Symbian 9) to an S60v3 one, Feature
        // Pack 1 first. Before start; a shortcut, or content of no platform
        // known, keeps the device there is.
        void pick_device_for(const std::string &path);

        // Start the emulator: its graphics driver, on the calling thread - the
        // frontend's, where its GL context is current, the only thread GL may
        // be used from - and its Symbian OS thread. The OS thread is not
        // frame-stepped (EKA2L1 has no "run one frame" call); it submits
        // graphics command lists, which run_frame processes.
        bool start(std::function<unsigned int()> framebuffer_getter);

        // The content the OS thread loads once it has finished bringing the
        // system up. Set before start.
        void queue_content(const std::string &path) { pending_content_ = path; }

        // On the frontend's thread, in retro_run: processes the command lists
        // the OS thread submits until the emulator presents a frame, or until
        // the timeout - a title that draws nothing must not take the frontend
        // down with it. Returns false on the timeout.
        bool run_frame();

        // Stops the OS thread and frees the graphics driver; on the frontend's
        // thread, while its context is still there.
        void shut_down();

        drivers::emu_window_libretro *window() { return window_.get(); }

        // The size of the frame the emulator last drew: the phone's screen in
        // its current mode, which a title may change (portrait to landscape).
        // False until something was drawn.
        bool frame_size(unsigned &width, unsigned &height) const;

        // The largest frame the core draws at one pixel of the frame to one
        // of the phone, and so what the frontend is asked to make room for.
        static constexpr unsigned MAX_FRAME_SIZE = 1280;

        // The longest side of a phone's screen (the E90's inner one is 800
        // wide): with the internal resolution, what the largest frame is.
        static constexpr unsigned MAX_SCREEN_SIDE = 800;

        // How many pixels of the frame a pixel of the phone's screen is drawn
        // as, each way. The window server composes the screen at this size,
        // and a title's EGL surfaces are made and drawn at it too, so 3D is
        // rendered sharper, not stretched. Set before start().
        void set_render_scale(const unsigned scale) { render_scale_.store(scale ? scale : 1); }
        static unsigned max_frame_size(const unsigned scale) {
            return std::max(MAX_FRAME_SIZE, MAX_SCREEN_SIDE * (scale ? scale : 1));
        }

        // A key of the phone, by its Symbian scan code (epoc::std_scan_code),
        // going down or up.
        void key(const std::uint32_t scan_code, const bool pressed);

        // The touch screen, in pixels of the frame. `action` is a
        // drivers::mouse_action: press, repeat (moved while down) or release.
        // `finger`: which of the screen's pointers (0 to 7), for touches at
        // once.
        void touch(const int x, const int y, const int action, const unsigned finger = 0);

        // One frame of audio for the frontend: `frames` stereo frames at
        // audio_driver_libretro::OUTPUT_RATE. Silence until the emulator's
        // audio driver is there.
        void mix_audio(std::int16_t *out, const std::size_t frames);

        // A classic N-Gage game card (its folder, or a .zip/.7z of it): copied
        // onto drive E before the system boots, so the application list sees
        // it, and remembered by the UID of its .app. Called on the OS thread
        // ahead of the bring-up; load_content then launches it.
        bool prepare_game_card(const std::string &path);

    private:
        bool install_package_and_launch(const std::string &path);
        bool install_ngage2_and_launch(const std::string &path);
        bool launch_uid(std::uint32_t uid);

        // What was installed from where, so the same file is not installed
        // again on every launch: a package's UID cannot be read without
        // installing it, so the answer is remembered rather than asked for.
        std::string index_path() const;
        std::uint32_t remembered_uid(const std::string &path) const;
        void remember_uid(const std::string &path, std::uint32_t uid);

        std::string data_root_;
        std::string pending_content_;

        // The data files the emulator reads at run time - the shaders, the
        // MIDI banks, the patch libraries - are carried inside the core
        // (embedded_data.cpp, generated by CMake) and written out under the
        // data directory, where runtime_resource_path then finds them.
        void unpack_resources();

        // What a frontend does once the device is set and the drivers are in
        // place, and before anything is launched: standalone's stage two.
        // On the OS thread.
        void finish_bring_up();
        bool brought_up_ = false;

        void os_thread_main();

        // The phone's screen, drawn into the frontend's framebuffer whenever
        // the window server has redrawn it. On the OS thread.
        void register_screen_callbacks();
        void draw_screen(epoc::screen *scr);

        // Set on the OS thread once the system is up, read by the frontend's
        // for input
        std::atomic<window_server *> winserv_{ nullptr };

        // -100 while a frame is with the graphics driver, as the driver's
        // wait_for expects
        int present_status_ = 0;

        std::atomic<unsigned> frame_width_{ 0 };
        std::atomic<unsigned> render_scale_{ 1 };
        std::atomic<unsigned> frame_height_{ 0 };

        std::unique_ptr<drivers::emu_window_libretro> window_;
        std::unique_ptr<drivers::graphics_driver> graphics_driver_;

        // Made on the OS thread while the frontend's already asks for audio
        std::unique_ptr<audio_driver_libretro> audio_driver_;
        std::mutex audio_driver_lock_;

        std::unique_ptr<std::thread> os_thread_;

        // Input: the frontend's keys and touches go to the window server from
        // a thread of their own. Handed over on the frontend's thread, they
        // took the kernel lock there, where the graphics driver runs: a timer
        // that held that lock and waited for the driver (a screen redraw)
        // never got it back, and the core froze at a key press.
        void queue_input(const drivers::input_event &evt);
        void input_thread_main();
        void stop_input_thread();
        std::unique_ptr<std::thread> input_thread_;
        std::mutex input_lock_;
        std::condition_variable input_cv_;
        std::deque<drivers::input_event> input_queue_;
        bool input_quit_ = false;

        std::atomic<bool> should_quit_{false};
        // Set by the OS thread as it returns: shut_down wakes an idle kernel
        // until then (an idle scheduler waits on an event nothing else sets)
        std::atomic<bool> os_thread_done_{false};

        // Set by the display hook, which runs inside run_frame
        bool frame_ready_ = false;
    };
}
