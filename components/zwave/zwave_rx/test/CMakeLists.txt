add_zpc_gtest(NAME test_zwave_rx_ncp_link
  SRCS test_zwave_rx_ncp_link.cpp ../src/zwave_rx_process.cpp ../src/zwave_rx_ncp_link.cpp
  LIBS threading config utils zwave_definitions
  INCLUDES ../src ../include ../../../zwave_api/include)
