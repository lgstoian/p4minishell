# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.16)

# The unit tests link the real shell and command components, so they must be
# built for the same target as the firmware.
set(IDF_TARGET esp32p4)

# Stage the shared headers into the generated config directory, which ESP-IDF
# puts on the global include path. The firmware project does the same for
# board_config.h; the tests also need p4minishell_config.h because the
# components resolve it through ${CMAKE_SOURCE_DIR}, which points at this
# directory rather than the repository root.
# Board profile selection, mirroring the firmware project: the same
# boards/<name>/board_config.h is staged. Override with -DP4_BOARD=<name>.
set(P4_BOARD "jc1060p470c" CACHE STRING "P4MiniShell board profile (see boards/ + PORTING.md)")

file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/config)
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/../boards/${P4_BOARD}/board_config.h
               ${CMAKE_BINARY_DIR}/config/board_config.h COPYONLY)
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/../boards/${P4_BOARD}/board_identity.h
               ${CMAKE_BINARY_DIR}/config/board_identity.h COPYONLY)
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/../p4minishell_config.h
               ${CMAKE_BINARY_DIR}/config/p4minishell_config.h COPYONLY)

# Layer the board-specific sdkconfig defaults on top of the shared test
# defaults (mirrors the firmware project; later files win).
set(SDKCONFIG_DEFAULTS
    "${CMAKE_CURRENT_SOURCE_DIR}/sdkconfig.defaults"
    "${CMAKE_CURRENT_SOURCE_DIR}/../boards/${P4_BOARD}/sdkconfig.defaults")

# Per-board generated sdkconfig (mirrors the firmware project). Re-derived from
# P4_BOARD on every configure so a reused build directory follows -DP4_BOARD;
# override with -DP4_SDKCONFIG=<path>. It lives in the BUILD directory: a copy in
# the source tree goes stale silently (IDF keeps the values an existing sdkconfig
# already has), and a stale one once made the test image abort in
# reclaim_startup_stack_memory_for_heap().
if(NOT P4_SDKCONFIG)
    set(P4_SDKCONFIG "${CMAKE_BINARY_DIR}/sdkconfig.${P4_BOARD}")
endif()
set(SDKCONFIG "${P4_SDKCONFIG}" CACHE FILEPATH
    "sdkconfig file for the active board profile (sdkconfig.<P4_BOARD>)" FORCE)

# Include the ESP-IDF project cmake
include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# Set test component directories.
# components/usb builds both the vendored USB host stack and the shell-facing
# USB module (usb.c); shell and command depend on it directly.
set(EXTRA_COMPONENT_DIRS
    ${CMAKE_CURRENT_SOURCE_DIR}/../boards/${P4_BOARD}/board_bsp
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/state_machine
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/event_bus
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/ansi
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/audio
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/shell
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/storage
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/strutil
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/batch
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/board_caps
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/boot
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/command
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/networking
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/portal
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/chat
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/epub
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/math_disp
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/cas
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/json
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/jsengine
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/rss
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/browser
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/zip
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/power_monitor
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/p4heap
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/p4crypto
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/vault
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/pim
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/swgcm
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/led
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/keyboard
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/display
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/editor
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/emoji
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/font
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/filetype
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/gfx
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/imagefile
${CMAKE_CURRENT_SOURCE_DIR}/../components/imgdec
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/markdown
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/mcp
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/modal
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/nativepay
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/nativeexec
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/selection
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/windows
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/header
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/clock
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/applib
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/tui
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/tab5kbd
${CMAKE_CURRENT_SOURCE_DIR}/../components/imu
${CMAKE_CURRENT_SOURCE_DIR}/../components/imagefmt
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/db
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/alarm
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/archive
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/video
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/gfx3d
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/usb
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/c6ota
${CMAKE_CURRENT_SOURCE_DIR}/../components/camera
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/certs
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/uitest
    ${CMAKE_CURRENT_SOURCE_DIR}/../managed_components/espressif__esp_hosted
    ${CMAKE_CURRENT_SOURCE_DIR}/../managed_components/espressif__esp_wifi_remote
    ${CMAKE_CURRENT_SOURCE_DIR}/../managed_components/espressif__esp_lvgl_port
    ${CMAKE_CURRENT_SOURCE_DIR}/../managed_components/espressif__esp_lcd_jd9165
    ${CMAKE_CURRENT_SOURCE_DIR}/../managed_components/espressif__esp_lcd_touch_gt911
    ${CMAKE_CURRENT_SOURCE_DIR}/../managed_components/espressif__esp_lcd_touch
    ${CMAKE_CURRENT_SOURCE_DIR}/../managed_components/espressif__usb_host_hid
    ${CMAKE_CURRENT_SOURCE_DIR}/../managed_components/espressif__usb_host_msc
    ${CMAKE_CURRENT_SOURCE_DIR}/../managed_components/lvgl__lvgl
    # zlib/expat left the IDF core in v5.x; components/zip and components/epub
    # (and now components/rss) require them, so the test project must stage the
    # same managed copies the firmware project resolves.
    ${CMAKE_CURRENT_SOURCE_DIR}/../managed_components/espressif__zlib
    ${CMAKE_CURRENT_SOURCE_DIR}/../managed_components/espressif__expat
)

# Let the active board profile add its backing BSP component dir(s); the same
# hook the firmware project includes, so the two projects never disagree.
include(${CMAKE_CURRENT_SOURCE_DIR}/../boards/${P4_BOARD}/board_bsp/extra_dirs.cmake)

# The on-board test image links every component and sits at the internal-SRAM
# ceiling: test_html.c keeps seven css_ruleset_t fixtures and at 96 rules each
# they are ~44 KB apiece (~308 KB in sram_high), which made ld discard newlib's
# .sbss sections. 64 rules is still far above any test stylesheet and is the cap
# the engine used before it was raised to 96 for the browser.
idf_build_set_property(COMPILE_DEFINITIONS "CSS_MAX_RULES=64" APPEND)

project(p4minishell_tests)

# The shared p4minishell_config.h lives in the repository root.
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/..)
