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
#include <gtest/gtest.h>
#include <csignal>
#include <cstdlib>
#include <cerrno>
#include <dlfcn.h>
#include <thread>
#include <unistd.h>

namespace
{
    int failing_signal = 0;
}

extern "C" int sigaction(int signal, const struct sigaction *action, struct sigaction *previous)
{
    if (signal == failing_signal) {
        errno = EINVAL;
        return -1;
    }
    using sigaction_function         = int (*)(int, const struct sigaction *, struct sigaction *);
    static const auto real_sigaction = reinterpret_cast<sigaction_function>(dlsym(RTLD_NEXT, "sigaction"));
    if (real_sigaction == nullptr) {
        _exit(1);
    }
    return real_sigaction(signal, action, previous);
}

TEST(StopSignals, HandlerInstallationFailureIsReported)
{
    for (const int signal: {SIGINT, SIGTERM}) {
        EXPECT_EXIT(
          {
              failing_signal = signal;
              std::exit(process_shutdown::setup_stop_signals() == SL_STATUS_FAIL ? 0 : 1);
          },
          testing::ExitedWithCode(0),
          "");
    }
}

TEST(StopSignals, IdlePollingAndCriticalOperationCompletionDoNotStop)
{
    EXPECT_EXIT(
      {
          process_shutdown::poll_stop_signals();
          if (process_shutdown::stop_requested() || process_shutdown::stop_now() || threading::threading::is_kill_switch_activated())
              _exit(1);
          if (!process_shutdown::try_begin_critical_operation() || process_shutdown::try_begin_critical_operation())
              _exit(1);
          process_shutdown::poll_stop_signals();
          if (process_shutdown::stop_now() || threading::threading::is_kill_switch_activated())
              _exit(1);
          process_shutdown::end_critical_operation();
          process_shutdown::poll_stop_signals();
          std::exit(!process_shutdown::critical_operation_running() && !process_shutdown::stop_now() && !threading::threading::is_kill_switch_activated() ? 0 : 1);
      },
      testing::ExitedWithCode(0),
      "");
}

TEST(StopSignals, NullWarningStillDefersShutdownUntilCompletion)
{
    EXPECT_EXIT(
      {
          if (process_shutdown::setup_stop_signals() != SL_STATUS_OK || !process_shutdown::try_begin_critical_operation(nullptr))
              _exit(1);
          raise(SIGTERM);
          process_shutdown::poll_stop_signals();
          process_shutdown::poll_stop_signals();
          if (!process_shutdown::stop_requested() || process_shutdown::stop_now() || threading::threading::is_kill_switch_activated())
              _exit(1);
          process_shutdown::end_critical_operation();
          process_shutdown::poll_stop_signals();
          std::exit(process_shutdown::stop_now() && threading::threading::is_kill_switch_activated() ? 0 : 1);
      },
      testing::ExitedWithCode(0),
      "");
}

// Real installed handlers handle either idle signal without allowing later admission.
TEST(StopSignals, IdleSignalStops)
{
    for (const int signal: {SIGINT, SIGTERM}) {
        EXPECT_EXIT(
          {
              if (process_shutdown::setup_stop_signals() != SL_STATUS_OK)
                  _exit(1);
              raise(signal);
              process_shutdown::poll_stop_signals();
              std::exit(process_shutdown::stop_requested() && !process_shutdown::try_begin_critical_operation() && threading::threading::is_kill_switch_activated() ? 0 : 1);
          },
          testing::ExitedWithCode(0),
          "");
    }
}
// First signal defers through completion, blocks new work and then requests normal shutdown.
TEST(StopSignals, FirstSignalDefersUntilCompletion)
{
    for (const int signal: {SIGINT, SIGTERM}) {
        EXPECT_EXIT(
          {
              if (process_shutdown::setup_stop_signals() != SL_STATUS_OK || !process_shutdown::try_begin_critical_operation())
                  _exit(1);
              raise(signal);
              process_shutdown::poll_stop_signals();
              if (!process_shutdown::critical_operation_running() || threading::threading::is_kill_switch_activated() || process_shutdown::try_begin_critical_operation())
                  _exit(1);
              process_shutdown::end_critical_operation();
              process_shutdown::poll_stop_signals();
              std::exit(!process_shutdown::critical_operation_running() && threading::threading::is_kill_switch_activated() ? 0 : 1);
          },
          testing::ExitedWithCode(0),
          "");
    }
}
// Mixed signals before a poll preserve deferral evidence and force immediate abandonment.
TEST(StopSignals, SecondSignalForcesStop)
{
    for (const int signal: {SIGINT, SIGTERM}) {
        EXPECT_EXIT(
          {
              if (process_shutdown::setup_stop_signals() != SL_STATUS_OK || !process_shutdown::try_begin_critical_operation())
                  _exit(1);
              raise(signal);
              raise(signal == SIGINT ? SIGTERM : SIGINT);
              process_shutdown::poll_stop_signals();
              std::exit(process_shutdown::forced_stop_requested() && threading::threading::is_kill_switch_activated() ? 0 : 1);
          },
          testing::ExitedWithCode(0),
          "");
    }
}
// Admission and signal transitions cannot both treat the process as idle.
TEST(StopSignals, SignalRacesAdmission)
{
    EXPECT_EXIT(
      {
          if (process_shutdown::setup_stop_signals() != SL_STATUS_OK)
              _exit(1);
          bool admitted = false;
          std::thread contender([&] { admitted = process_shutdown::try_begin_critical_operation(); });
          raise(SIGTERM);
          contender.join();
          if (!process_shutdown::stop_requested() || process_shutdown::try_begin_critical_operation())
              _exit(1);
          if (admitted) {
              if (process_shutdown::forced_stop_requested())
                  _exit(1);
              process_shutdown::end_critical_operation();
          } else if (!process_shutdown::forced_stop_requested())
              _exit(1);
          process_shutdown::poll_stop_signals();
          std::exit(threading::threading::is_kill_switch_activated() ? 0 : 1);
      },
      testing::ExitedWithCode(0),
      "");
}
