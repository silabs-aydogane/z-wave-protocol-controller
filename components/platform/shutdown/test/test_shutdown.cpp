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

#include "shutdown.hpp"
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
              std::exit(platform::shutdown::setup_stop_signals() == SL_STATUS_FAIL ? 0 : 1);
          },
          testing::ExitedWithCode(0),
          "");
    }
}

TEST(StopSignals, IdlePollingAndCriticalOperationCompletionDoNotStop)
{
    EXPECT_EXIT(
      {
          platform::shutdown::poll_stop_signals();
          if (platform::shutdown::stop_requested() || platform::shutdown::stop_now() || threading::threading::is_kill_switch_activated())
              _exit(1);
          if (!platform::shutdown::try_begin_critical_operation() || platform::shutdown::try_begin_critical_operation())
              _exit(1);
          platform::shutdown::poll_stop_signals();
          if (platform::shutdown::stop_now() || threading::threading::is_kill_switch_activated())
              _exit(1);
          platform::shutdown::end_critical_operation();
          platform::shutdown::poll_stop_signals();
          std::exit(!platform::shutdown::critical_operation_running() && !platform::shutdown::stop_now() && !threading::threading::is_kill_switch_activated() ? 0 : 1);
      },
      testing::ExitedWithCode(0),
      "");
}

TEST(StopSignals, NullWarningStillDefersShutdownUntilCompletion)
{
    EXPECT_EXIT(
      {
          if (platform::shutdown::setup_stop_signals() != SL_STATUS_OK || !platform::shutdown::try_begin_critical_operation(nullptr))
              _exit(1);
          raise(SIGTERM);
          platform::shutdown::poll_stop_signals();
          platform::shutdown::poll_stop_signals();
          if (!platform::shutdown::stop_requested() || platform::shutdown::stop_now() || threading::threading::is_kill_switch_activated())
              _exit(1);
          platform::shutdown::end_critical_operation();
          platform::shutdown::poll_stop_signals();
          std::exit(platform::shutdown::stop_now() && threading::threading::is_kill_switch_activated() ? 0 : 1);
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
              if (platform::shutdown::setup_stop_signals() != SL_STATUS_OK)
                  _exit(1);
              raise(signal);
              platform::shutdown::poll_stop_signals();
              std::exit(platform::shutdown::stop_requested() && !platform::shutdown::try_begin_critical_operation() && threading::threading::is_kill_switch_activated() ? 0 : 1);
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
              if (platform::shutdown::setup_stop_signals() != SL_STATUS_OK || !platform::shutdown::try_begin_critical_operation())
                  _exit(1);
              raise(signal);
              platform::shutdown::poll_stop_signals();
              if (!platform::shutdown::critical_operation_running() || threading::threading::is_kill_switch_activated() || platform::shutdown::try_begin_critical_operation())
                  _exit(1);
              platform::shutdown::end_critical_operation();
              platform::shutdown::poll_stop_signals();
              std::exit(!platform::shutdown::critical_operation_running() && threading::threading::is_kill_switch_activated() ? 0 : 1);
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
              if (platform::shutdown::setup_stop_signals() != SL_STATUS_OK || !platform::shutdown::try_begin_critical_operation())
                  _exit(1);
              raise(signal);
              raise(signal == SIGINT ? SIGTERM : SIGINT);
              platform::shutdown::poll_stop_signals();
              std::exit(platform::shutdown::forced_stop_requested() && threading::threading::is_kill_switch_activated() ? 0 : 1);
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
          if (platform::shutdown::setup_stop_signals() != SL_STATUS_OK)
              _exit(1);
          bool admitted = false;
          std::thread contender([&] { admitted = platform::shutdown::try_begin_critical_operation(); });
          raise(SIGTERM);
          contender.join();
          if (!platform::shutdown::stop_requested() || platform::shutdown::try_begin_critical_operation())
              _exit(1);
          if (admitted) {
              if (platform::shutdown::forced_stop_requested())
                  _exit(1);
              platform::shutdown::end_critical_operation();
          } else if (!platform::shutdown::forced_stop_requested())
              _exit(1);
          platform::shutdown::poll_stop_signals();
          std::exit(threading::threading::is_kill_switch_activated() ? 0 : 1);
      },
      testing::ExitedWithCode(0),
      "");
}
