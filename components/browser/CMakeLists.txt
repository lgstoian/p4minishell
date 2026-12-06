# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
idf_component_register(
    SRCS "src/browser_cache.c" "src/browser_engine.c" "src/browser_app.c"
    INCLUDE_DIRS "include" "."
    REQUIRES
        tui
        markdown
        p4heap
        shell
        storage
        networking
        jsengine
        gfx
        ansi
        imagefile
        imgdec
        emoji
        font
        applib
        modal
        clock
        audio
        strutil
    PRIV_REQUIRES freertos
)
