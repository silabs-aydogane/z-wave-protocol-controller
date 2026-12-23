add_library(shutdown STATIC src/shutdown.cpp)

target_include_directories(
  shutdown
  PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/include>)

target_link_libraries(shutdown PUBLIC common PRIVATE threading log)

if(UNIT_TEST)
  add_subdirectory(test)
endif()
