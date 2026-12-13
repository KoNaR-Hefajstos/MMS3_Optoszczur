cmake_minimum_required(VERSION 3.20.0)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(mms3_swiatloszczur)

if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/secrets.h)
    message(FATAL_ERROR
        "src/secrets.h is missing. Copy src/secrets.h.example to src/secrets.h "
        "and fill in the Wi-Fi and Discord webhook details.")
endif()

target_sources(app PRIVATE
    src/main.c
    src/light_hat.c
    src/wifi.c
    src/discord.c
)
