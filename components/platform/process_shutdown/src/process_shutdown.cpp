/******************************************************************************
 * # License
 * <b>Copyright 2026 Silicon Laboratories Inc. www.silabs.com</b>
 ******************************************************************************
 * The licensor of this software is Silicon Laboratories Inc. Your use of this
 * software is governed by the terms of Silicon Labs Master Software License
 * Agreement (MSLA) available at
 * www.silabs.com/about-us/legal/master-software-license-agreement. This
 * software is distributed to you in Source Code format and is governed by the
 * sections of the MSLA applicable to Source Code.
 *
 *****************************************************************************/

#include "process_shutdown.hpp"
#include "threading.hpp"
#include "log.h"
#include <atomic>
#include <csignal>

namespace process_shutdown
{
    namespace
    {
        constexpr unsigned running   = 1;
        constexpr unsigned requested = 2;
        constexpr unsigned forced    = 4;
        constexpr unsigned deferred  = 8;
        static_assert(std::atomic<unsigned>::is_always_lock_free);
        constinit std::atomic<unsigned> state {0};
        std::atomic<const char *> deferred_warning {nullptr};

        bool stop_is_due(unsigned observed) noexcept
        {
            return (observed & forced) != 0 || ((observed & requested) != 0 && (observed & running) == 0);
        }

        void signal_handler(int /*signal*/) noexcept
        {
            auto old = state.load();
            unsigned next;
            do {
                next = old | requested;
                if ((old & requested) != 0 || (old & running) == 0) {
                    next |= forced;
                } else {
                    next |= deferred;
                }
            } while (!state.compare_exchange_weak(old, next));
        }
    }  // namespace
    bool try_begin_critical_operation(const char *deferred_stop_warning) noexcept
    {
        unsigned idle = 0;
        if (!state.compare_exchange_strong(idle, running)) {
            return false;
        }
        deferred_warning.store(deferred_stop_warning);
        return true;
    }
    void end_critical_operation() noexcept
    {
        state.fetch_and(~running);
    }
    bool critical_operation_running() noexcept
    {
        return (state.load() & running) != 0;
    }
    bool stop_requested() noexcept
    {
        return (state.load() & requested) != 0;
    }

    bool forced_stop_requested() noexcept
    {
        return (state.load() & forced) != 0;
    }

    bool stop_now() noexcept
    {
        return stop_is_due(state.load());
    }

    sl_status_t setup_stop_signals()
    {
        struct sigaction action {};
        action.sa_handler = signal_handler;
        sigemptyset(&action.sa_mask);
        sigaddset(&action.sa_mask, SIGINT);
        sigaddset(&action.sa_mask, SIGTERM);
        // Preserve EINTR handling: do not enable SA_RESTART.
        if (sigaction(SIGINT, &action, nullptr) != 0 || sigaction(SIGTERM, &action, nullptr) != 0) {
            return SL_STATUS_FAIL;
        }
        return SL_STATUS_OK;
    }
    void poll_stop_signals()
    {
        static bool logged  = false;  // Only called by the main thread.
        const auto observed = state.load();
        const auto *warning = deferred_warning.load();
        if ((observed & deferred) != 0 && !logged && warning != nullptr) {
            logged = true;
            sl_log_warning("process_shutdown", "%s", warning);
        }
        if (stop_is_due(observed)) {
            threading::threading::kill_switch_activate();
        }
    }
}  // namespace process_shutdown
