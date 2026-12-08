cmake_minimum_required(VERSION 3.20)

project(AbpMcp2221
    VERSION 1.1.0
    DESCRIPTION "Honeywell ABP pressure sensor over MCP2221 USB-I2C bridge"
    LANGUAGES CXX)

if(NOT WIN32)
    message(FATAL_ERROR "This project uses the Windows HID API and builds on Windows only.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Static CRT: the DLL and the EXE run without the VC++ redistributable.
# (Safe here: only plain C types cross the DLL boundary.)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# DLL and EXE land in the same folder so the test program finds the DLL.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

if(MSVC)
    add_compile_options(/W4 /utf-8 /permissive-)
endif()

add_subdirectory(core)
add_subdirectory(test)
