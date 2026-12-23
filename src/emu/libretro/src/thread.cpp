// Copyright (c) 2026 EKA2L1 Team.
// SPDX-License-Identifier: GPL-2.0-or-later

#include <libretro_state.h>

#include <common/log.h>
#include <common/thread.h>
#include <drivers/graphics/backend/context_libretro.h>
#include <kernel/kernel.h>

#include <chrono>
#include <thread>

namespace eka2l1::libretro {
    // EKA2L1 runs its Symbian OS on a thread of its own and has no "run one
    // frame" entry point, so a core cannot step it a frame at a time. Its
    // graphics driver, though, only processes the command lists that thread
    // submits, and GL may only be used on the thread the frontend's context is
    // current on - so the driver lives there: created here (from
    // context_reset) and run from retro_run, which processes lists until the
    // emulator presents a frame.
    bool emulator::start(std::function<unsigned int()> framebuffer_getter) {
        if (!symsys) {
            return false;
        }

        if (graphics_driver_ || os_thread_) {
            return true;
        }

        should_quit_.store(false);
        os_thread_done_.store(false);
        {
            const std::lock_guard<std::mutex> guard(input_lock_);
            input_quit_ = false;
        }
        frame_ready_ = false;
        present_status_ = 0;
        frame_width_.store(0);
        frame_height_.store(0);

        // Where "the screen" is. The context does not create anything - the
        // frontend's is current on this thread - it only answers with the
        // framebuffer the frontend wants drawn into, per frame.
        drivers::graphics::gl_context_libretro::set_framebuffer_getter(framebuffer_getter);

        window_ = std::make_unique<drivers::emu_window_libretro>();
        window_->init("EKA2L1", eka2l1::vec2(0, 0), 0);

        graphics_driver_ = drivers::create_graphics_driver(drivers::graphic_api::opengl,
            window_->get_window_system_info());

        if (!graphics_driver_) {
            LOG_ERROR(FRONTEND_CMDLINE, "Could not create the graphics driver");
            window_.reset();
            return false;
        }

        // A frame has been drawn into the frontend's framebuffer: run_frame
        // stops there and hands it to the frontend.
        graphics_driver_->set_display_hook([this]() {
            frame_ready_ = true;
        });

        symsys->set_graphics_driver(graphics_driver_.get());

        os_thread_ = std::make_unique<std::thread>([this]() {
            os_thread_main();
        });

        return true;
    }

    bool emulator::run_frame() {
        if (!graphics_driver_) {
            return false;
        }

        frame_ready_ = false;

        // Less than a frame of the frontend's: with nothing new to show it
        // repeats the last one at its usual rate, and a run's worth of sound
        // (1/60 s) never takes longer than that to come
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(12);

        while (!frame_ready_ && !should_quit_.load()) {
            const auto left = std::chrono::duration_cast<std::chrono::microseconds>(deadline - std::chrono::steady_clock::now()).count();
            if (left <= 0) {
                break;
            }

            if (!graphics_driver_->run_once(static_cast<int>(left))) {
                break;
            }
        }

        return frame_ready_;
    }

    void emulator::os_thread_main() {
        common::set_thread_name("EKA2L1 Symbian OS");

        // On this thread, as in standalone: the services started here talk to
        // the graphics driver, which the frontend's thread runs meanwhile.
        // A game card goes onto drive E before the boot, as on a phone with
        // the card in; the content after it, into a system that has booted.
        if (!pending_content_.empty()) {
            prepare_game_card(pending_content_);
        }
        finish_bring_up();

        if (!pending_content_.empty()) {
            if (!load_content(pending_content_)) {
                LOG_ERROR(FRONTEND_CMDLINE, "Could not start {}", pending_content_);
            }
            pending_content_.clear();
        }

        while (!should_quit_.load()) {
            symsys->loop();
        }
        os_thread_done_.store(true);
    }

    void emulator::shut_down() {
        should_quit_.store(true);

        // Aborted first: the OS thread may be waiting on the driver for a
        // command to finish, or for room in its queue, and returns from both
        // once it is aborted.
        if (graphics_driver_) {
            graphics_driver_->abort();
        }

        if (os_thread_ && os_thread_->joinable()) {
            // With no guest thread to run (a title that did not start, or
            // one waiting on a timer) the scheduler idles on an event that
            // only a new ready thread sets: woken until the thread is out
            while (!os_thread_done_.load()) {
                if (symsys) {
                    if (kernel_system *kern = symsys->get_kernel_system()) {
                        kern->stop_cores_idling();
                    }
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            os_thread_->join();
        }

        os_thread_.reset();

        // Its last event may wait for the kernel lock until the driver's
        // abort above has let a timer go: joined before the window server
        // it hands events to goes
        stop_input_thread();

        // The window server goes with the system
        winserv_.store(nullptr);

        // The system keeps the driver until it is gone (below): its teardown
        // frees what it holds on it, and code there takes the driver as set

        // The system first: its windows, surfaces and bitmaps free what they
        // hold on the driver as they go, which the driver (aborted above)
        // drops unrun. Freed before it, they did so on a destroyed driver
        // (RetroArch crashed on closing a Symbian^3 game).
        symsys.reset();
        app_settings.reset();

        // Its GL objects go with the frontend's context still current
        graphics_driver_.reset();
        window_.reset();

        // After the system, whose streams are the driver's
        {
            const std::lock_guard<std::mutex> guard(audio_driver_lock_);
            audio_driver_.reset();
        }
        brought_up_ = false;
    }
}
