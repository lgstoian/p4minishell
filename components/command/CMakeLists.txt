# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
idf_component_register(
    SRCS "command.c" "breadcrumb_commands.c" "command_ui.c" "config_cmd.c" "db_commands.c" "security_commands.c"
"alarm_commands.c" "gfind_commands.c" "audio_commands.c" "tui_commands.c" "periph_commands.c" "power_commands.c"
"serial_commands.c" "font_commands.c" "md_commands.c" "json_commands.c" "gfx_commands.c" "image_commands.c" "asset_commands.c" "pkg_commands.c" "plot_commands.c" "header_commands.c" "ui_commands.c" "csv_commands.c" "export_commands.c" "import_commands.c" "pim_commands.c" "sync_commands.c" "netsvc_commands.c" 
"archive_commands.c" "crypt_commands.c" "vault_commands.c" "userial_commands.c" "imu_commands.c" "screen_commands.c" "certs_commands.c" "edit_record_commands.c" "cas_commands.c" "math_disp_commands.c" "chat_commands.c" "epub_commands.c" "js_commands.c" "browser_commands.c" "webapp_commands.c" "command_redirect.c" "modal_commands.c" "native_commands.c" "os_commands.c" "video_commands.c" "audioengine_commands.c" "engine3d_commands.c" "reg_commands.c" "lib_commands.c" "mcp_commands.c" "store_commands.c" "download_commands.c" "rss_commands.c"
    INCLUDE_DIRS "." "${CMAKE_SOURCE_DIR}"
    REQUIRES
        ansi
        emoji
        imagefile
        applib
        archive
        audio
        alarm
        batch
        board_caps
        camera
        certs
        db
        display
        editor
        font
        header
        imagefmt
        imgdec
        keyboard
        markdown
        filetype
        storage
        windows
        shell
        strutil
        clock
        networking
        power_monitor
        c6ota
        usb
        led
        tab5kbd
        imu
        modal
        tui
        gfx
        uitest
        mbedtls
        p4heap
        pim
        p4crypto
        vault
        swgcm
        board_bsp
        espressif__esp_lvgl_port
        lvgl__lvgl
        esp_adc
        fatfs
        esp_pm
        epub
        math_disp
        cas
        chat
        json
        jsengine
        rss
        mcp
        browser
        nativepay
        nativeexec
        video
        gfx3d
        zip
)
