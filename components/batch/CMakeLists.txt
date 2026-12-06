# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
idf_component_register(
    SRCS "batch.c" "batch_env.c" "batch_forf.c" "batch_expr.c" "batch_io.c" "batch_dim.c" "batch_str.c" "batch_map.c" "batch_trap.c" "calc.c" "himem.c" "sync.c" "svc.c" "error_strings.c"
    INCLUDE_DIRS "." "${CMAKE_SOURCE_DIR}"
    REQUIRES
        shell
        storage
        strutil
        modal
        markdown
        filetype
        tui
        clock
        board_bsp
        p4heap
        ansi
)
