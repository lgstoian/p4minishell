# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
idf_component_register(
    SRCS "p4crypto.c"
    INCLUDE_DIRS "include"
    REQUIRES mbedtls swgcm esp_hw_support freertos
)
