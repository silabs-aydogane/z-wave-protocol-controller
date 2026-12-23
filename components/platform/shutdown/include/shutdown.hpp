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

#ifndef PLATFORM_SHUTDOWN_HPP
#define PLATFORM_SHUTDOWN_HPP
#include "sl_status.h"
namespace platform::shutdown
{
    // Process-lifetime, signal-safe admission/stop arbitration. No object capture.
    // The warning must remain valid for the process lifetime. Logged by the main thread.
    bool try_begin_critical_operation(const char *deferred_stop_warning = "Shutdown is deferred until the critical operation ends. A second SIGINT or SIGTERM stops the process now.") noexcept;
    void end_critical_operation() noexcept;
    bool critical_operation_running() noexcept;
    bool stop_requested() noexcept;
    bool forced_stop_requested() noexcept;
    bool stop_now() noexcept;
    sl_status_t setup_stop_signals();
    // Main-thread polling performs logging and kill-switch activation outside signals.
    void poll_stop_signals();
}  // namespace platform::shutdown
#endif
