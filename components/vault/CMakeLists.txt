# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
idf_component_register(
    SRCS "vault.c"
    INCLUDE_DIRS "."
    REQUIRES p4crypto mbedtls esp_timer freertos storage shell
)
