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
#include <gtest/gtest.h>
#include <array>
#include <sys/poll.h>
#include <sys/socket.h>
#include <unistd.h>

extern zwave_component::zwave_rx_process *zwave_rx_process_instance;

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
}  // namespace
