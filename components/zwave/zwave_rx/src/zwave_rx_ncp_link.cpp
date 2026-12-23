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
#include <sys/poll.h>
#include <unistd.h>
#include <errno.h>
#include <chrono>

extern zwave_component::zwave_rx_process *zwave_rx_process_instance;

namespace zwave_component
{
    namespace
    {
        // Bounds a single write() call so a full TTY buffer or a stuck bootloader cannot hang this call forever.
        constexpr std::chrono::seconds write_timeout {5};

        class ncp_link_impl : public ncp_link
        {
            public:
                sl_status_t info(zwapi_chip_data_t &chip, zwapi_protocol_version_information_t &protocol) override
                {
                    zwapi_get_chip_data(&chip);
                    return zwapi_get_protocol_version(&protocol);
                }

                sl_status_t enter_bootloader() override
                {
                    if (zwave_rx_process_instance == nullptr) {
                        return SL_STATUS_FAIL;
                    }
                    return zwave_rx_process_instance->enter_bootloader();
                }

                sl_status_t write(const uint8_t *data, size_t length) override
                {
                    if (zwave_rx_process_instance == nullptr) {
                        return SL_STATUS_FAIL;
                    }
                    const int fd        = zwave_rx_process_instance->connection_fd();
                    const auto deadline = std::chrono::steady_clock::now() + write_timeout;
                    size_t done         = 0;
                    while (done < length) {
                        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
                        if (remaining.count() <= 0) {
                            return SL_STATUS_TIMEOUT;
                        }
                        // Wait for room in the TTY output buffer so a stuck bootloader cannot block here forever.
                        pollfd pfd       = {fd, POLLOUT, 0};
                        const int result = poll(&pfd, 1, static_cast<int>(remaining.count()));
                        if (result < 0) {
                            if (errno == EINTR) {
                                continue;
                            }
                            return SL_STATUS_FAIL;
                        }
                        if (result == 0) {
                            return SL_STATUS_TIMEOUT;
                        }
                        if ((pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
                            return SL_STATUS_FAIL;
                        }
                        const ssize_t written = ::write(fd, data + done, length - done);
                        if (written < 0) {
                            if (errno == EINTR || errno == EAGAIN) {
                                continue;
                            }
                            return SL_STATUS_FAIL;
                        }
                        if (written == 0) {
                            // Mirrors zwapi_serial_put_buffer: a zero-length write means the connection is gone.
                            return SL_STATUS_FAIL;
                        }
                        done += static_cast<size_t>(written);
                    }
                    return SL_STATUS_OK;
                }

                int read(uint8_t *buffer, size_t size, uint32_t timeout_ms) override
                {
                    if (zwave_rx_process_instance == nullptr) {
                        return -1;
                    }
                    pollfd pfd = {zwave_rx_process_instance->connection_fd(), POLLIN, 0};
                    int result;
                    while ((result = poll(&pfd, 1, timeout_ms)) < 0) {
                        if (errno != EINTR) {
                            return -1;
                        }
                    }
                    if (result == 0) {
                        return 0;
                    }
                    // A hangup can coexist with unread bytes; drain them before reporting EOF.
                    if ((pfd.revents & (POLLERR | POLLNVAL)) != 0 || ((pfd.revents & POLLHUP) != 0 && (pfd.revents & POLLIN) == 0)) {
                        return -1;
                    }
                    ssize_t count;
                    while ((count = ::read(pfd.fd, buffer, size)) < 0) {
                        if (errno != EINTR) {
                            return -1;
                        }
                    }
                    return count == 0 ? -1 : static_cast<int>(count);
                }

                sl_status_t reconnect() override
                {
                    if (zwave_rx_process_instance == nullptr) {
                        return SL_STATUS_FAIL;
                    }
                    return zwave_rx_process_instance->reconnect();
                }
        };
    }  // namespace

    ncp_link &get_ncp_link()
    {
        static ncp_link_impl instance;
        return instance;
    }
}  // namespace zwave_component
