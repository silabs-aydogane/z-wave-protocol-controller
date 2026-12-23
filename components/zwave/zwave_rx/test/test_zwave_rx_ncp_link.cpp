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

#include "zwave_rx_ncp_link.hpp"
#include "zwave_rx_process.hpp"
#include "zwave_rx_process.h"
#include "zwave_rx_internals.h"
#include "zpc_config.h"
#include <gtest/gtest.h>
#include <array>
#include <future>
#include <sys/poll.h>
#include <sys/socket.h>
#include <unistd.h>

extern zwave_component::zwave_rx_process *zwave_rx_process_instance;

namespace
{
    int reconnect_fd                 = -1;
    sl_status_t connect_status       = SL_STATUS_OK;
    bool lose_connection_in_listener = false;
}  // namespace

extern "C" sl_status_t zwave_rx_init(const zwapi_connection_params_t *, int *fd, int16_t, int16_t, int16_t, zwave_controller_region_t, zwave_lr_channel_t)
{
    *fd = reconnect_fd;
    return connect_status;
}

extern "C" void zwave_rx_on_zwave_api_started()
{
    if (lose_connection_in_listener) {
        zwave_rx_process_on_connection_lost();
    }
}

extern "C" const zpc_config_t *zpc_get_config()
{
    static const auto config = [] {
        zpc_config_t value {};
        value.zwave_rf_region  = "EU";
        value.zwave_lr_channel = "";
        return value;
    }();
    return &config;
}

extern "C" sl_status_t zwapi_suspend()
{
    return SL_STATUS_OK;
}
extern "C" void zwapi_resume() {}
extern "C" void zwapi_destroy() {}
extern "C" void zwapi_notify_connection_lost()
{
    zwave_rx_process_on_connection_lost();
}
extern "C" bool zwapi_poll()
{
    return false;
}
extern "C" sl_status_t zwapi_log_to_file_enable(const char *)
{
    return SL_STATUS_OK;
}
extern "C" sl_status_t zwapi_log_to_file_disable()
{
    return SL_STATUS_OK;
}
extern "C" sl_status_t zwapi_enable_auto_program_mode()
{
    return SL_STATUS_OK;
}
extern "C" void zwave_rx_shutdown() {}
extern "C" void zwapi_get_chip_data(zwapi_chip_data_t *) {}
extern "C" sl_status_t zwapi_get_protocol_version(zwapi_protocol_version_information_t *)
{
    return SL_STATUS_OK;
}

extern "C" void zwave_network_management_publish_remove_failed_report(zwave_node_id_t, const char *)
{
    ADD_FAILURE() << "Unexpected network management report during an NCP link read test";
}

namespace
{
    class test_rx_process : public zwave_component::zwave_rx_process
    {
        public:
            void set_fd(int fd)
            {
                zpc_connection_fd = fd;
            }

            void prepare_reconnect()
            {
                port_release_requested = true;
                kill_switch_is_active  = false;
            }

            bool restart_pending() const
            {
                return api_restart_pending;
            }
    };

    class NcpLinkRead : public testing::Test
    {
        protected:
            test_rx_process process;
            std::array<int, 2> sockets {-1, -1};
            zwave_component::zwave_rx_process *previous = nullptr;

            void SetUp() override
            {
                previous = zwave_rx_process_instance;
                ASSERT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets.data()), 0);
                process.set_fd(sockets[0]);
                zwave_rx_process_instance = &process;
            }

            void TearDown() override
            {
                zwave_rx_process_instance = previous;
                for (const auto fd: sockets) {
                    if (fd >= 0) {
                        close(fd);
                    }
                }
            }

            int read(uint8_t *buffer, size_t size)
            {
                return zwave_component::get_ncp_link().read(buffer, size, 10);
            }
    };

    TEST_F(NcpLinkRead, DrainsBufferedBytesBeforeReportingHangup)
    {
        const std::array<uint8_t, 5> frame {0x01, 0x03, 0x00, 0x0a, 0xf6};
        ASSERT_EQ(::write(sockets[1], frame.data(), frame.size()), static_cast<ssize_t>(frame.size()));
        ASSERT_EQ(close(sockets[1]), 0);
        sockets[1] = -1;

        pollfd pfd {sockets[0], POLLIN, 0};
        ASSERT_EQ(poll(&pfd, 1, 100), 1);
        ASSERT_NE(pfd.revents & POLLIN, 0);
        ASSERT_NE(pfd.revents & POLLHUP, 0);

        std::array<uint8_t, 5> received {};
        ASSERT_EQ(read(received.data(), 2), 2);
        ASSERT_EQ(read(received.data() + 2, received.size() - 2), 3);
        EXPECT_EQ(received, frame);
        EXPECT_EQ(read(received.data(), received.size()), -1);
    }

    TEST_F(NcpLinkRead, LiveConnectionStillReadsAndTimesOut)
    {
        uint8_t received = 0;
        EXPECT_EQ(read(&received, 1), 0);
        const uint8_t sent = 0x43;
        ASSERT_EQ(::write(sockets[1], &sent, 1), 1);
        ASSERT_EQ(read(&received, 1), 1);
        EXPECT_EQ(received, sent);
        EXPECT_EQ(read(&received, 1), 0);
    }

    TEST_F(NcpLinkRead, InvalidDescriptorStillFails)
    {
        ASSERT_EQ(close(sockets[0]), 0);
        sockets[0]       = -1;
        uint8_t received = 0;
        EXPECT_EQ(read(&received, 1), -1);
    }

    class NcpReconnect : public NcpLinkRead
    {
        protected:
            void SetUp() override
            {
                NcpLinkRead::SetUp();
                process.prepare_reconnect();
                reconnect_fd                = sockets[0];
                connect_status              = SL_STATUS_OK;
                lose_connection_in_listener = false;
            }

            sl_status_t reconnect_with_rx()
            {
                auto result         = std::async(std::launch::async, [&] { return process.reconnect(); });
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
                while (!process.restart_pending() && std::chrono::steady_clock::now() < deadline) {
                    std::this_thread::yield();
                }
                if (!process.restart_pending()) {
                    process.stop();
                    ADD_FAILURE() << "RX restart handshake was not requested";
                } else {
                    static_cast<threading::threading &>(process).run();
                }
                return result.get();
            }
    };

    TEST_F(NcpReconnect, HealthyHandshakeSucceeds)
    {
        EXPECT_EQ(reconnect_with_rx(), SL_STATUS_OK);
        EXPECT_FALSE(threading::threading::is_kill_switch_activated());
        EXPECT_FALSE(process.restart_pending());
        EXPECT_FALSE(process.defer_connection_loss());
    }

    TEST_F(NcpReconnect, HangupDuringFirstRxPollReturnsFailureWithoutShutdown)
    {
        ASSERT_EQ(close(sockets[1]), 0);
        sockets[1] = -1;
        EXPECT_EQ(reconnect_with_rx(), SL_STATUS_FAIL);
        static_cast<threading::threading &>(process).run();
        EXPECT_FALSE(threading::threading::is_kill_switch_activated());
        EXPECT_FALSE(process.restart_pending());
        EXPECT_FALSE(process.defer_connection_loss());
    }

    TEST_F(NcpReconnect, ListenerConnectionLossReturnsFailureWithoutShutdown)
    {
        lose_connection_in_listener = true;
        EXPECT_EQ(reconnect_with_rx(), SL_STATUS_FAIL);
        EXPECT_FALSE(threading::threading::is_kill_switch_activated());
    }

    TEST_F(NcpReconnect, InvalidDescriptorDuringHandshakeReturnsFailureWithoutShutdown)
    {
        ASSERT_EQ(close(sockets[0]), 0);
        reconnect_fd = sockets[0];
        sockets[0]   = -1;
        EXPECT_EQ(reconnect_with_rx(), SL_STATUS_FAIL);
        EXPECT_FALSE(threading::threading::is_kill_switch_activated());
    }

    TEST_F(NcpReconnect, LaterHealthyReconnectClearsPreviousFailure)
    {
        lose_connection_in_listener = true;
        EXPECT_EQ(reconnect_with_rx(), SL_STATUS_FAIL);
        lose_connection_in_listener = false;
        process.prepare_reconnect();
        EXPECT_EQ(reconnect_with_rx(), SL_STATUS_OK);
        EXPECT_FALSE(threading::threading::is_kill_switch_activated());
    }

    TEST_F(NcpReconnect, FailedConnectionDoesNotWaitForRxAndRestoresNormalLossHandling)
    {
        connect_status = SL_STATUS_FAIL;
        EXPECT_EQ(process.reconnect(), SL_STATUS_FAIL);
        EXPECT_FALSE(process.restart_pending());
        EXPECT_FALSE(process.defer_connection_loss());
        zwave_rx_process_on_connection_lost();
        EXPECT_TRUE(threading::threading::is_kill_switch_activated());
    }
}  // namespace
