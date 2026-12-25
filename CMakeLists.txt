cmake_minimum_required(VERSION 3.15)
project(trading_engine)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include_directories(include)
find_package(Threads REQUIRED)
include(FetchContent)

# --- Google Benchmark ---
FetchContent_Declare(
  benchmark
  GIT_REPOSITORY https://github.com/google/benchmark.git
  GIT_TAG v1.8.3
)
set(BENCHMARK_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(benchmark)

# --- Google Test ---
FetchContent_Declare(
  googletest
  GIT_REPOSITORY https://github.com/google/googletest.git
  GIT_TAG v1.14.0
)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

# --- Executables ---
# 1. Main Engine
add_executable(engine src/main.cpp src/OrderBook.cpp src/TCPServer.cpp)
target_link_libraries(engine Threads::Threads)

# 2. Network Client
add_executable(client src/client.cpp)

# 3. Benchmark
add_executable(engine_benchmark src/benchmark.cpp src/OrderBook.cpp)
target_link_libraries(engine_benchmark benchmark::benchmark Threads::Threads)

# 4. Unit Tests
add_executable(engine_test src/test.cpp src/OrderBook.cpp src/TCPServer.cpp)
target_link_libraries(engine_test gtest_main Threads::Threads)
