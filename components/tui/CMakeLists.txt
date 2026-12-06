# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
idf_component_register(
    SRCS "tui.c" "tui_page_shot.c" "tui_fonts.c" "tui_pane.c" "tui_modal.c"
    INCLUDE_DIRS "." "${CMAKE_SOURCE_DIR}"
    REQUIRES
        shell
        header
        windows
        selection
        ansi
        emoji
        display
        gfx
        font
        p4heap
        freertos
        espressif__esp_lvgl_port
        lvgl__lvgl
)
