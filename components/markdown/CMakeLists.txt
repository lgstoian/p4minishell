# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
idf_component_register(
    SRCS "markdown.c" "markdown_html.c" "markdown_print.c" "html_read.c" "dom.c" "dom_arena.c" "dom_xml.c" "css.c" "css_color.c" "dom_render.c" "dom_image.c" "render_stats.c"
    INCLUDE_DIRS "." "${CMAKE_SOURCE_DIR}"
    REQUIRES
        esp_system
        ansi
        gfx
        p4heap
        strutil
        expat
)
