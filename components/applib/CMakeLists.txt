# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
idf_component_register(
    SRCS "applib.c" "applib_tui.c" "applib_gamepad.c" "applib_time.c" "applib_state.c"
    INCLUDE_DIRS "." "${CMAKE_SOURCE_DIR}"
    REQUIRES
        shell
        clock
        storage
        db
        tui
        ansi
        heap
        p4heap
        esp_timer
        freertos
)
