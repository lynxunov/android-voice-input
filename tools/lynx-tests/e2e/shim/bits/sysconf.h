// bionic header used by voiceinput.cpp; glibc has it in unistd.h
#pragma once
#include <unistd.h>
#include <chrono>
using std::chrono::duration_cast;   // clang/C++20 finds it by argument lookup, g++ in C++17 does not
