add_library(process_shutdown STATIC src/process_shutdown.cpp)

target_include_directories(
  process_shutdown
  PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/include>)

target_link_libraries(process_shutdown PUBLIC common PRIVATE threading log)

if(UNIT_TEST)
  add_subdirectory(test)
endif()
