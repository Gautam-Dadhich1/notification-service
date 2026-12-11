cmake_minimum_required(VERSION 3.16)
project(notification_service CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

enable_testing()
find_package(GTest REQUIRED)
add_executable(unit_tests tests/test_user.cpp)
target_include_directories(unit_tests PRIVATE src)
target_link_libraries(unit_tests GTest::gtest_main)
add_test(NAME unit COMMAND unit_tests)

find_package(Boost CONFIG REQUIRED)
find_package(Threads REQUIRED)
find_path(HIREDIS_INCLUDE hiredis/hiredis.h HINTS /opt/homebrew/include REQUIRED)
find_library(HIREDIS_LIB hiredis HINTS /opt/homebrew/lib REQUIRED)

add_executable(notifier src/main.cpp)
target_include_directories(notifier PRIVATE ${HIREDIS_INCLUDE})
target_link_libraries(notifier Boost::headers ${HIREDIS_LIB} Threads::Threads)

add_executable(loadgen loadtest/loadgen.cpp)
target_include_directories(loadgen PRIVATE ${HIREDIS_INCLUDE})
target_link_libraries(loadgen Boost::headers ${HIREDIS_LIB} Threads::Threads)
