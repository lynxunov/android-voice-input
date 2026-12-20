# Host test for app/src/main/cpp/lynx_fd_files.c: builds transcribe.cpp like the app (shared libraries, libc++
# linked statically, the same wrap include) and loads a model through "/proc/self/fd/N" after dropping the
# permission to re-open it. See run_fdload_test.sh.
cmake_minimum_required(VERSION 3.22)
project(lynx_fdload C CXX)
set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
set(SKBUILD ON)   # like app/src/main/cpp/CMakeLists.txt: shared libtranscribe + ggml
set(APP_CPP ${CMAKE_CURRENT_LIST_DIR}/../../../../app/src/main/cpp)
add_subdirectory(${APP_CPP}/transcribe.cpp transcribe)
include(${APP_CPP}/lynx_fd_files.cmake)
add_executable(fdload_test fdload_test.cpp)
target_include_directories(fdload_test PRIVATE ${APP_CPP}/transcribe.cpp/include)
target_link_libraries(fdload_test PRIVATE transcribe)

# byte-exact stream check of the wrapper itself (random seeks and read sizes through std::ifstream and fopen)
add_executable(fdstream_test fdstream_test.cpp ${APP_CPP}/lynx_fd_files.c)
target_link_options(fdstream_test PRIVATE "LINKER:--wrap=fopen" "LINKER:--wrap=stat")
