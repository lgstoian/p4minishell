/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file test_batch_control.c
 * @brief Unit tests for the pure batch control-flow helpers.
 *
 * Covers the label scanner (batch_label_is_line / batch_label_extract) and the
 * BASIC `on <expr> goto|gosub <targets>` parser (batch_on_parse /
 * batch_on_select) that back `goto`/`gosub`/`return`/`on`. These are the exact
 * helpers the executor uses, exposed for testing (no duplicated logic).
 *
 * Pure string parsing with no hardware dependency.
 */

#include "unity.h"
#include "batch.h"

#include <string.h>

/**
 * v1.6 trap /on event surface. Folded into an existing registered suite since
 * test_main.c owns the RUN_TEST list and is not part of this change.
 */
static void check_trap_event_helpers(void)
{
    TEST_ASSERT_EQUAL_INT(BATCH_TRAP_ERRORLEVEL,
                         batch_trap_parse_events("errorlevel"));
    TEST_ASSERT_EQUAL_INT(BATCH_TRAP_EXIT | BATCH_TRAP_INT,
                         batch_trap_parse_events("exit,int"));
    TEST_ASSERT_EQUAL_INT(BATCH_TRAP_INT, batch_trap_parse_events("INT"));
    TEST_ASSERT_EQUAL_INT(0, batch_trap_parse_events("bogus"));
    TEST_ASSERT_EQUAL_INT(0, batch_trap_parse_events(NULL));

    trap_init();
    batch_set_errorlevel(0);
    TEST_ASSERT_TRUE(batch_trap_on_event(BATCH_TRAP_ERRORLEVEL | BATCH_TRAP_INT,
                                        ":recover"));
    TEST_ASSERT_TRUE(trap_handler_installed());
    TEST_ASSERT_EQUAL_STRING(":recover", trap_handler_label());

    /* A handler for other events stays armed (one-shot fires only on match). */
    TEST_ASSERT_FALSE(batch_trap_fire_event(BATCH_TRAP_EXIT));
    TEST_ASSERT_TRUE(trap_handler_installed());

    batch_set_errorlevel(3);
    TEST_ASSERT_TRUE(batch_trap_fire_event(BATCH_TRAP_INT));
    TEST_ASSERT_FALSE(trap_handler_installed());
    TEST_ASSERT_EQUAL_INT(0, batch_get_errorlevel());
    {
        const char *code = shell_env_get("TRAP_CODE");

        TEST_ASSERT_NOT_NULL(code);
        TEST_ASSERT_EQUAL_STRING("3", code);
    }
    trap_init();
}

/**
 * v1.6 `try`/`finally` pure scope stack. These are the exact helpers the
 * frame-unwind hook uses; the LIFO order and the errorlevel contract are
 * checked here so a cleanup can never silently swallow a failure. Folded into
 * an existing registered suite since test_main.c owns the RUN_TEST list.
 */
static void check_try_finally_helpers(void)
{
    batch_try_state_t state;
    char catch_label[64];
    char finally_label[64];
    int i;

    batch_try_state_init(&state);
    TEST_ASSERT_EQUAL_INT(0, batch_try_depth(&state));
    TEST_ASSERT_FALSE(batch_try_pop(&state, catch_label, sizeof(catch_label),
                                   finally_label, sizeof(finally_label)));
    TEST_ASSERT_FALSE(batch_try_set_finally(&state, ":clean"));
    TEST_ASSERT_FALSE(batch_try_push(&state, "bare"));   /* labels need ':' */

    TEST_ASSERT_TRUE(batch_try_push(&state, ":catch1"));
    TEST_ASSERT_EQUAL_INT(1, batch_try_depth(&state));
    TEST_ASSERT_TRUE(batch_try_set_finally(&state, ":clean1"));
    TEST_ASSERT_TRUE(batch_try_push(&state, ":catch2"));
    TEST_ASSERT_TRUE(batch_try_set_finally(&state, ":clean2"));

    /* Unwind is LIFO: the innermost cleanup runs first. */
    TEST_ASSERT_TRUE(batch_try_pop(&state, catch_label, sizeof(catch_label),
                                  finally_label, sizeof(finally_label)));
    TEST_ASSERT_EQUAL_STRING(":catch2", catch_label);
    TEST_ASSERT_EQUAL_STRING(":clean2", finally_label);
    TEST_ASSERT_EQUAL_INT(1, batch_try_depth(&state));
    TEST_ASSERT_TRUE(batch_try_pop(&state, catch_label, sizeof(catch_label),
                                  finally_label, sizeof(finally_label)));
    TEST_ASSERT_EQUAL_STRING(":catch1", catch_label);
    TEST_ASSERT_EQUAL_STRING(":clean1", finally_label);
    TEST_ASSERT_EQUAL_INT(0, batch_try_depth(&state));
    TEST_ASSERT_FALSE(batch_try_pop(&state, catch_label, sizeof(catch_label),
                                   finally_label, sizeof(finally_label)));

    /* Capacity is bounded and NULL is safe. */
    for (i = 0; i < BATCH_TRY_SCOPE_MAX; i++) {
        TEST_ASSERT_TRUE(batch_try_push(&state, ":scope"));
    }
    TEST_ASSERT_FALSE(batch_try_push(&state, ":overflow"));
    batch_try_state_init(&state);
    batch_try_state_init(NULL);
    TEST_ASSERT_FALSE(batch_try_push(NULL, ":x"));
    TEST_ASSERT_FALSE(batch_try_set_finally(NULL, ":x"));
    TEST_ASSERT_FALSE(batch_try_pop(NULL, catch_label, sizeof(catch_label),
                                   finally_label, sizeof(finally_label)));
    TEST_ASSERT_EQUAL_INT(0, batch_try_depth(NULL));

    /* A zero cleanup code cannot swallow a failure; an explicit non-zero
     * code is the cleanup's own verdict. */
    TEST_ASSERT_EQUAL_INT(7, batch_try_final_errorlevel(7, 0));
    TEST_ASSERT_EQUAL_INT(9, batch_try_final_errorlevel(7, 9));
    TEST_ASSERT_EQUAL_INT(0, batch_try_final_errorlevel(0, 0));
    TEST_ASSERT_EQUAL_INT(3, batch_try_final_errorlevel(3, 0));
}

/* ========================================================================
 * LABEL SCANNING
 * ======================================================================== */

void test_batch_label_is_line(void)
{
    TEST_ASSERT_TRUE(batch_label_is_line(":loop"));
    TEST_ASSERT_TRUE(batch_label_is_line("  :loop"));
    TEST_ASSERT_TRUE(batch_label_is_line("\t:loop echo x"));
    TEST_ASSERT_TRUE(batch_label_is_line("::comment"));
    TEST_ASSERT_TRUE(batch_label_is_line(":"));
    TEST_ASSERT_FALSE(batch_label_is_line("echo x"));
    TEST_ASSERT_TRUE(batch_label_is_line(": "));       /* still a label line */
    TEST_ASSERT_FALSE(batch_label_is_line(""));
    TEST_ASSERT_FALSE(batch_label_is_line(NULL));
}

void test_batch_label_extract(void)
{
    char name[64];

    batch_label_extract(":loop", name, sizeof(name));
    TEST_ASSERT_EQUAL_STRING("loop", name);

    batch_label_extract("   :loop arg1 arg2", name, sizeof(name));
    TEST_ASSERT_EQUAL_STRING("loop", name);

    batch_label_extract(":100", name, sizeof(name));
    TEST_ASSERT_EQUAL_STRING("100", name);

    batch_label_extract(":Mixed.Case-2", name, sizeof(name));
    TEST_ASSERT_EQUAL_STRING("Mixed.Case-2", name);

    batch_label_extract("::comment text", name, sizeof(name));
    TEST_ASSERT_EQUAL_STRING(":comment", name);

    /* A label line with only the colon yields an empty name. */
    batch_label_extract(":", name, sizeof(name));
    TEST_ASSERT_EQUAL_STRING("", name);

    /* Over-long names are truncated to the buffer width. */
    batch_label_extract(":abcdefghij", name, 5);
    TEST_ASSERT_EQUAL_STRING("abcd", name);
    TEST_ASSERT_EQUAL_INT(0, name[4]);

    /* NULL inputs never dereference. */
    batch_label_extract(NULL, name, sizeof(name));
    batch_label_extract(":x", NULL, sizeof(name));
    batch_label_extract(":x", name, 0);
}

/* ========================================================================
 * `on <expr> goto|gosub|call <targets>` PARSER
 * ======================================================================== */

static void expect_on(const char *want_expr, bool want_gosub, const char *want_targets,
                      int argc, char *argv[])
{
    char expr[256];
    char targets[256];
    bool is_gosub = false;

    TEST_ASSERT_TRUE(batch_on_parse(argc, argv, expr, sizeof(expr), &is_gosub,
                                    targets, sizeof(targets)));
    TEST_ASSERT_EQUAL_STRING(want_expr, expr);
    TEST_ASSERT_EQUAL_STRING(want_targets, targets);
    TEST_ASSERT_EQUAL_INT(want_gosub ? 1 : 0, is_gosub ? 1 : 0);
}

void test_batch_on_parse(void)
{
    {
        char *argv[] = { "on", "2", "goto", ":a,:b,:c" };
        expect_on("2", false, ":a,:b,:c", 4, argv);
    }
    {
        char *argv[] = { "on", "1", "gosub", ":sub" };
        expect_on("1", true, ":sub", 4, argv);
    }
    {
        char *argv[] = { "on", "1", "call", "a, b" };
        expect_on("1", true, "a, b", 4, argv);
    }
    {
        /* Uppercase keyword, multi-token expression. */
        char *argv[] = { "on", "1", "+", "1", "GOTO", "l1,l2" };
        expect_on("1 + 1", false, "l1,l2", 6, argv);
    }
    {
        char *argv[] = { "on", "%c%", "goto", ":x" };
        expect_on("%c%", false, ":x", 4, argv);
    }

    /* Malformed forms are rejected. */
    {
        char *argv[] = { "on" };
        char expr[16];
        char targets[16];
        bool g = false;
        TEST_ASSERT_FALSE(batch_on_parse(1, argv, expr, sizeof(expr), &g, targets, sizeof(targets)));
    }
    {
        char *argv[] = { "on", "1", "goto" };   /* no targets */
        char expr[16];
        char targets[16];
        bool g = false;
        TEST_ASSERT_FALSE(batch_on_parse(3, argv, expr, sizeof(expr), &g, targets, sizeof(targets)));
    }
    {
        char *argv[] = { "on", "goto", ":x" };  /* no expression */
        char expr[16];
        char targets[16];
        bool g = false;
        TEST_ASSERT_FALSE(batch_on_parse(3, argv, expr, sizeof(expr), &g, targets, sizeof(targets)));
    }
    {
        char *argv[] = { "on", "1", "jump", ":x" }; /* no keyword */
        char expr[16];
        char targets[16];
        bool g = false;
        TEST_ASSERT_FALSE(batch_on_parse(4, argv, expr, sizeof(expr), &g, targets, sizeof(targets)));
    }
}

void test_batch_on_select(void)
{
    {
        char targets[] = ":a,:b,:c";
        TEST_ASSERT_EQUAL_STRING(":a", batch_on_select(targets, 1));
    }
    {
        char targets[] = ":a,:b,:c";
        TEST_ASSERT_EQUAL_STRING(":c", batch_on_select(targets, 3));
    }
    {
        char targets[] = "a, b ,  c ";
        TEST_ASSERT_EQUAL_STRING("b", batch_on_select(targets, 2));
    }
    {
        char targets[] = "only";
        TEST_ASSERT_EQUAL_STRING("only", batch_on_select(targets, 1));
    }
    {
        /* Out of range falls through (NULL) on both ends. */
        char targets[] = "a,b";
        TEST_ASSERT_NULL(batch_on_select(targets, 0));
    }
    {
        char targets[] = "a,b";
        TEST_ASSERT_NULL(batch_on_select(targets, 3));
    }
    {
        /* A single empty entry is still a valid (empty) selection. */
        char targets[] = "";
        const char *sel = batch_on_select(targets, 1);
        TEST_ASSERT_NOT_NULL(sel);
        TEST_ASSERT_EQUAL_STRING("", sel);
    }
}

/* ========================================================================
 * `on` EXPRESSION -> TARGET SELECTION (integration of the two helpers)
 * ======================================================================== */

void test_batch_on_dispatch_selection(void)
{
    char targets[] = ":one,:two,:three";
    int32_t index = 0;
    const char *error = NULL;

    TEST_ASSERT_TRUE(shell_expr_evaluate("1 + 1", &index, &error));
    TEST_ASSERT_EQUAL_INT32(2, index);
    TEST_ASSERT_EQUAL_STRING(":two", batch_on_select(targets, (int)index));

    /* Re-split the same buffer for a different index. */
    char again[] = ":one,:two,:three";
    TEST_ASSERT_TRUE(shell_expr_evaluate("4 - 1", &index, &error));
    TEST_ASSERT_EQUAL_INT32(3, index);
    TEST_ASSERT_EQUAL_STRING(":three", batch_on_select(again, (int)index));

    /* An out-of-range result yields no selection (fall through). */
    TEST_ASSERT_TRUE(shell_expr_evaluate("9", &index, &error));
    char none[] = ":one,:two,:three";
    TEST_ASSERT_NULL(batch_on_select(none, (int)index));

    check_trap_event_helpers();
    check_try_finally_helpers();
}

/* ========================================================================
 * `for /L` NUMERIC SET PARSER
 * ======================================================================== */

void test_batch_forl_parse(void)
{
    int32_t start = 0;
    int32_t step = 0;
    int32_t end = 0;

    TEST_ASSERT_TRUE(shell_forl_parse("1,1,5", &start, &step, &end));
    TEST_ASSERT_EQUAL_INT32(1, start);
    TEST_ASSERT_EQUAL_INT32(1, step);
    TEST_ASSERT_EQUAL_INT32(5, end);

    TEST_ASSERT_TRUE(shell_forl_parse(" 10 , -2 , 4 ", &start, &step, &end));
    TEST_ASSERT_EQUAL_INT32(10, start);
    TEST_ASSERT_EQUAL_INT32(-2, step);
    TEST_ASSERT_EQUAL_INT32(4, end);

    /* Zero step, wrong arity, non-numeric text, and trailing garbage fail. */
    TEST_ASSERT_FALSE(shell_forl_parse("1,0,5", &start, &step, &end));
    TEST_ASSERT_FALSE(shell_forl_parse("1,1", &start, &step, &end));
    TEST_ASSERT_FALSE(shell_forl_parse("1,1,5,7", &start, &step, &end));
    TEST_ASSERT_FALSE(shell_forl_parse("a,1,5", &start, &step, &end));
    TEST_ASSERT_FALSE(shell_forl_parse("1,1,5x", &start, &step, &end));
    TEST_ASSERT_FALSE(shell_forl_parse("", &start, &step, &end));
    TEST_ASSERT_FALSE(shell_forl_parse(NULL, &start, &step, &end));
    TEST_ASSERT_FALSE(shell_forl_parse("1,1,5", NULL, &step, &end));
}

/* ========================================================================
 * `for /A` PREFIX COLLECTION + `switch` MATCHER
 * ======================================================================== */

void test_batch_fora_collect(void)
{
    char names[64][32];
    int n;

    shell_env_set("TST[2]", "b");
    shell_env_set("TST[10]", "j");
    shell_env_set("TST[X]", "x");
    shell_env_set("OTHER[1]", "o");
    shell_env_set("TST", "plain");
    shell_env_set("TSTX[1]", "prefix-but-no-bracket");

    n = shell_fora_collect("TST", names, 64);
    TEST_ASSERT_EQUAL_INT(3, n);
    TEST_ASSERT_EQUAL_STRING("TST[2]", names[0]);
    TEST_ASSERT_EQUAL_STRING("TST[10]", names[1]);
    TEST_ASSERT_EQUAL_STRING("TST[X]", names[2]);

    /* Case-insensitive prefix; empty prefix and NULL-safe. */
    n = shell_fora_collect("tst", names, 64);
    TEST_ASSERT_EQUAL_INT(3, n);
    TEST_ASSERT_EQUAL_INT(0, shell_fora_collect("", names, 64));
    TEST_ASSERT_EQUAL_INT(0, shell_fora_collect(NULL, names, 64));
    TEST_ASSERT_EQUAL_INT(0, shell_fora_collect("TST", NULL, 64));
    TEST_ASSERT_EQUAL_INT(0, shell_fora_collect("NOPE", names, 64));

    shell_env_set("TST[2]", "");
    shell_env_set("TST[10]", "");
    shell_env_set("TST[X]", "");
    shell_env_set("OTHER[1]", "");
    shell_env_set("TST", "");
    shell_env_set("TSTX[1]", "");
}

void test_batch_switch_select(void)
{
    char *cases1[] = { "setup:cfg", "diag:dg" };
    char *cases2[] = { "C:\\x:lbl", "other:oo" };
    char *cases3[] = { "nocolon", "a:b" };

    TEST_ASSERT_EQUAL_STRING("cfg", shell_switch_select("setup", cases1, 2));
    TEST_ASSERT_EQUAL_STRING("dg", shell_switch_select("DIAG", cases1, 2));
    TEST_ASSERT_NULL(shell_switch_select("nope", cases1, 2));
    /* Split on the LAST colon so a match containing one survives. */
    TEST_ASSERT_EQUAL_STRING("lbl", shell_switch_select("C:\\x", cases2, 2));
    /* Entries without a colon never match. */
    TEST_ASSERT_NULL(shell_switch_select("nocolon", cases3, 2));
    TEST_ASSERT_EQUAL_STRING("b", shell_switch_select("a", cases3, 2));
    TEST_ASSERT_NULL(shell_switch_select(NULL, cases1, 2));
    TEST_ASSERT_NULL(shell_switch_select("setup", NULL, 2));
    TEST_ASSERT_NULL(shell_switch_select("setup", cases1, 0));
}

/* ========================================================================
 * `while` CONDITION KEYWORD TRANSLATION
 * ======================================================================== */

void test_batch_while_keywords(void)
{
    char out[64];

    shell_while_translate_keywords("%n% LSS 3", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("%n% < 3", out);
    shell_while_translate_keywords("a GEQ b", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("a >= b", out);
    shell_while_translate_keywords("x EQU 1", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("x == 1", out);

    /* Non-keywords pass through; NULL is safe. */
    shell_while_translate_keywords("1", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("1", out);
    shell_while_translate_keywords("LESSER", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("LESSER", out);
    shell_while_translate_keywords(NULL, out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("", out);
    shell_while_translate_keywords("1", NULL, 0);
}

/* ========================================================================
 * `shift /n` START-INDEX PARSER
 * ======================================================================== */

void test_batch_shift_parse_start(void)
{
    int start = -1;

    /* Plain forms: /0 is a full slide, /n preserves the slots before n. */
    TEST_ASSERT_TRUE(shell_shift_parse_start("/0", 4, &start));
    TEST_ASSERT_EQUAL(0, start);
    TEST_ASSERT_TRUE(shell_shift_parse_start("/1", 4, &start));
    TEST_ASSERT_EQUAL(1, start);
    TEST_ASSERT_TRUE(shell_shift_parse_start("/3", 4, &start));
    TEST_ASSERT_EQUAL(3, start);
    TEST_ASSERT_TRUE(shell_shift_parse_start("\\2", 4, &start));
    TEST_ASSERT_EQUAL(2, start);

    /* Out of range (nothing left to slide), non-numeric, and NULL refuse. */
    TEST_ASSERT_FALSE(shell_shift_parse_start("/4", 4, &start));
    TEST_ASSERT_FALSE(shell_shift_parse_start("/9", 2, &start));
    TEST_ASSERT_FALSE(shell_shift_parse_start("/", 4, &start));
    TEST_ASSERT_FALSE(shell_shift_parse_start("/x", 4, &start));
    TEST_ASSERT_FALSE(shell_shift_parse_start("/1x", 4, &start));
    TEST_ASSERT_FALSE(shell_shift_parse_start("1", 4, &start));
    TEST_ASSERT_FALSE(shell_shift_parse_start(NULL, 4, &start));
    TEST_ASSERT_FALSE(shell_shift_parse_start("/1", 4, NULL));
    TEST_ASSERT_FALSE(shell_shift_parse_start("/1", -1, &start));
}

/* ========================================================================
 * `for /f` OPTION DEFAULTS
 * ======================================================================== */

void test_batch_forf_option_defaults(void)
{
    shell_forf_options_t opts;

    shell_forf_options_default(&opts);
    /* cmd.exe parity: `;`-led lines are comments unless `eol=` overrides. */
    TEST_ASSERT_EQUAL(';', opts.eol);
    TEST_ASSERT_EQUAL_STRING(" \t", opts.delims);
    TEST_ASSERT_EQUAL(0, opts.skip);
    TEST_ASSERT_FALSE(opts.usebackq);

    /* NULL is safe. */
    shell_forf_options_default(NULL);
}

/* ========================================================================
 * GLUED-ECHO DETECTOR
 * ======================================================================== */

void test_shell_parser_echo_glued(void)
{
    char sep = '\0';
    const char *rest = NULL;

    /* All four DOS separators glue, any case; the remainder is reported. */
    TEST_ASSERT_TRUE(shell_command_echo_glued("echo.", &sep, &rest));
    TEST_ASSERT_EQUAL('.', sep);
    TEST_ASSERT_EQUAL_STRING("", rest);
    TEST_ASSERT_TRUE(shell_command_echo_glued("ECHO.", NULL, NULL));
    TEST_ASSERT_TRUE(shell_command_echo_glued("echo/", &sep, &rest));
    TEST_ASSERT_EQUAL('/', sep);
    TEST_ASSERT_TRUE(shell_command_echo_glued("Echo(", &sep, &rest));
    TEST_ASSERT_EQUAL('(', sep);
    TEST_ASSERT_TRUE(shell_command_echo_glued("echo:", &sep, &rest));
    TEST_ASSERT_EQUAL(':', sep);
    TEST_ASSERT_TRUE(shell_command_echo_glued("echo.Hello", NULL, &rest));
    TEST_ASSERT_EQUAL_STRING("Hello", rest);
    /* A text remainder is reported for the on/off words too: the renderer
     * prints them literally instead of toggling echo. */
    TEST_ASSERT_TRUE(shell_command_echo_glued("echo.on", NULL, &rest));
    TEST_ASSERT_EQUAL_STRING("on", rest);

    /* Plain echo, other commands, other glue chars, and NULL stay false. */
    TEST_ASSERT_FALSE(shell_command_echo_glued("echo", NULL, NULL));
    TEST_ASSERT_FALSE(shell_command_echo_glued("ECHO", NULL, NULL));
    TEST_ASSERT_FALSE(shell_command_echo_glued("echo ", NULL, NULL));
    TEST_ASSERT_FALSE(shell_command_echo_glued("echo-", NULL, NULL));
    TEST_ASSERT_FALSE(shell_command_echo_glued("echox", NULL, NULL));
    TEST_ASSERT_FALSE(shell_command_echo_glued("ec", NULL, NULL));
    TEST_ASSERT_FALSE(shell_command_echo_glued("", NULL, NULL));
    TEST_ASSERT_FALSE(shell_command_echo_glued(NULL, NULL, NULL));
    TEST_ASSERT_FALSE(shell_command_echo_glued(NULL, &sep, &rest));
}

/**
 * v1.8.1 regression: `str /split` was keyed on `flag == 'P'`, which no switch
 * produces (`/split` and `/sub` both start with 's'), so the split branch was
 * unreachable and printed "unknown switch /split". `%RANDOM(lo,hi)%` was also
 * blocked by `shell_expand_name_like` (it rejected the parentheses) and
 * printed literally. Both now behave.
 */
void test_batch_str_split_and_bounded_random(void)
{
    char *split_argv[] = {"str", "/split", "SPL", ",", "DST"};
    char *empty_argv[] = {"str", "/split", "SPL", "", "BAD"};
    char out[64];

    shell_env_set("SPL", "a,b,c");
    batch_set_errorlevel(0);
    shell_command_str(5, split_argv);
    TEST_ASSERT_EQUAL_INT(0, batch_get_errorlevel());
    TEST_ASSERT_EQUAL_STRING("a", shell_env_get("DST[0]"));
    TEST_ASSERT_EQUAL_STRING("b", shell_env_get("DST[1]"));
    TEST_ASSERT_EQUAL_STRING("c", shell_env_get("DST[2]"));
    TEST_ASSERT_EQUAL_STRING("3", shell_env_get("DST.__len"));

    /* An empty delimiter is an explicit error, never a strstr() spin. */
    batch_set_errorlevel(0);
    shell_command_str(5, empty_argv);
    TEST_ASSERT_EQUAL_INT(1, batch_get_errorlevel());

    /* %RANDOM(lo,hi)% expands to one digit inside [1,6], not the literal. */
    shell_expand_variables("%RANDOM(1,6)%", out, sizeof(out));
    TEST_ASSERT_EQUAL_INT(1, (int)strlen(out));
    TEST_ASSERT_TRUE(out[0] >= '1' && out[0] <= '6');

    /* An oversized span stays numeric and cannot divide by a zero limit. */
    shell_expand_variables("%RANDOM(0,99999)%", out, sizeof(out));
    TEST_ASSERT_TRUE(strlen(out) > 0);
    TEST_ASSERT_TRUE(out[0] >= '0' && out[0] <= '9');
    shell_env_set("SPL", NULL);
}
