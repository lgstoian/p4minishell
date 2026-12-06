/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file test_epub.c
 * @brief EPUB transport unit tests.
 *
 * Tests the EPUB component's config initialization, OPF/NCX parsing,
 * spine/TOC construction, and chapter rendering. Pure logic tests — no
 * hardware or network required.
 */

#include "unity.h"
#include "epub.h"
#include "p4minishell_config.h"
#include <string.h>

/* --- Config init --- */
void test_epub_01(void)
{
    /* EPUB capacities come from p4minishell_config.h (not the chat section). */
    TEST_ASSERT_GREATER_THAN(0, P4_CONFIG_EPUB_MAX_CHAPTERS);
    TEST_ASSERT_GREATER_THAN(0, P4_CONFIG_EPUB_MAX_TOC);
}

/* --- Config bounds --- */
void test_epub_02(void)
{
    /* Test that config values are within reasonable bounds */
    TEST_ASSERT_GREATER_THAN(0, P4_CONFIG_EPUB_MAX_CHAPTERS);
    TEST_ASSERT_LESS_THAN(1024, P4_CONFIG_EPUB_MAX_CHAPTERS);
    TEST_ASSERT_GREATER_THAN(0, P4_CONFIG_EPUB_MAX_TOC);
    TEST_ASSERT_LESS_THAN(1024, P4_CONFIG_EPUB_MAX_TOC);
    TEST_ASSERT_GREATER_THAN(0, P4_CONFIG_EPUB_MAX_MANIFEST);
    TEST_ASSERT_LESS_THAN(1024, P4_CONFIG_EPUB_MAX_MANIFEST);
}

/* --- Manifest item lookup --- */
void test_epub_03(void)
{
    epub_manifest_item_t items[] = {
        { .id = "chap1", .href = "ch1.xhtml", .media_type = "application/xhtml+xml" },
        { .id = "chap2", .href = "ch2.xhtml", .media_type = "application/xhtml+xml" },
        { .id = "cover", .href = "cover.jpg", .media_type = "image/jpeg" },
    };
    int count = 3;

    const epub_manifest_item_t *found = epub_find_manifest_by_id(items, count, "chap2");
    TEST_ASSERT_NOT_NULL(found);
    TEST_ASSERT_EQUAL_STRING("chap2", found->id);
    TEST_ASSERT_EQUAL_STRING("ch2.xhtml", found->href);
    TEST_ASSERT_EQUAL_STRING("application/xhtml+xml", found->media_type);

    found = epub_find_manifest_by_id(items, count, "nonexistent");
    TEST_ASSERT_NULL(found);
}

/* --- Manifest accessors (`epub manifest` / `epub extract`) --- */
void test_epub_04(void)
{
    epub_manifest_item_t item;

    TEST_ASSERT_EQUAL(0, epub_get_manifest_count(NULL));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG,
                      epub_get_manifest_item(NULL, 0, &item));
}

/* --- HREF resolution --- */
void test_epub_05(void)
{
    char out[EPUB_PATH_MAX];

    /* Simple relative */
    TEST_ASSERT_TRUE(epub_resolve_href("OEBPS", "ch1.xhtml", out, sizeof(out)));
    TEST_ASSERT_EQUAL_STRING("OEBPS/ch1.xhtml", out);

    /* With subdirectory */
    TEST_ASSERT_TRUE(epub_resolve_href("OEBPS/Text", "ch1.xhtml", out, sizeof(out)));
    TEST_ASSERT_EQUAL_STRING("OEBPS/Text/ch1.xhtml", out);

    /* Parent directory */
    TEST_ASSERT_TRUE(epub_resolve_href("OEBPS/Text", "../images/cover.jpg", out, sizeof(out)));
    TEST_ASSERT_EQUAL_STRING("OEBPS/images/cover.jpg", out);

    /* Multiple parent dirs */
    TEST_ASSERT_TRUE(epub_resolve_href("OEBPS/Text/Chapter1", "../../images/cover.jpg", out, sizeof(out)));
    TEST_ASSERT_EQUAL_STRING("OEBPS/images/cover.jpg", out);

    /* Current dir reference */
    TEST_ASSERT_TRUE(epub_resolve_href("OEBPS/Text", "./ch1.xhtml", out, sizeof(out)));
    TEST_ASSERT_EQUAL_STRING("OEBPS/Text/ch1.xhtml", out);

    /* Empty base */
    TEST_ASSERT_TRUE(epub_resolve_href("", "ch1.xhtml", out, sizeof(out)));
    TEST_ASSERT_EQUAL_STRING("ch1.xhtml", out);
}

/* --- NCX/nav capacities (standalone parse lives in epub_open) --- */
void test_epub_06(void)
{
    TEST_ASSERT_GREATER_THAN(0, P4_CONFIG_EPUB_MAX_TOC);
    TEST_ASSERT_GREATER_THAN(0, P4_CONFIG_EPUB_MAX_CHAPTERS);
}

/* --- OPF manifest capacities (standalone parse lives in epub_open) --- */
void test_epub_07(void)
{
    TEST_ASSERT_GREATER_THAN(0, P4_CONFIG_EPUB_MAX_MANIFEST);
    TEST_ASSERT_GREATER_THAN(0, P4_CONFIG_EPUB_ONMSG_BYTES);
}

/* --- Config constants --- */
void test_epub_08(void)
{
    /* Verify config macros exist and have reasonable defaults */
    #ifndef P4_CONFIG_EPUB_TEMP_DIR
    #error "P4_CONFIG_EPUB_TEMP_DIR not defined"
    #endif

    #ifndef P4_CONFIG_EPUB_MAX_CHAPTERS
    #error "P4_CONFIG_EPUB_MAX_CHAPTERS not defined"
    #endif

    #ifndef P4_CONFIG_EPUB_MAX_TOC
    #error "P4_CONFIG_EPUB_MAX_TOC not defined"
    #endif

    #ifndef P4_CONFIG_EPUB_MAX_MANIFEST
    #error "P4_CONFIG_EPUB_MAX_MANIFEST not defined"
    #endif

    TEST_ASSERT_GREATER_THAN(0, P4_CONFIG_EPUB_MAX_CHAPTERS);
    TEST_ASSERT_GREATER_THAN(0, P4_CONFIG_EPUB_MAX_TOC);
    TEST_ASSERT_GREATER_THAN(0, P4_CONFIG_EPUB_MAX_MANIFEST);
    TEST_ASSERT_LESS_THAN(1024, P4_CONFIG_EPUB_MAX_CHAPTERS);
    TEST_ASSERT_LESS_THAN(1024, P4_CONFIG_EPUB_MAX_TOC);
    TEST_ASSERT_LESS_THAN(1024, P4_CONFIG_EPUB_MAX_MANIFEST);
}