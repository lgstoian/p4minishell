/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file test_cas.c
 * @brief CAS component unit tests.
 */

#include "unity.h"
#include "cas.h"
#include "p4minishell_config.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>

/* --- Config init --- */
void test_cas_01(void)
{
    cas_expr_t *expr = cas_expr_new();
    TEST_ASSERT_NOT_NULL(expr);
    cas_expr_free(expr);
}

/* --- Config bounds --- */
void test_cas_02(void)
{
    /* Test that config values are within reasonable bounds */
    TEST_ASSERT_GREATER_THAN(0, CAS_MAX_EXPR_NODES);
    TEST_ASSERT_LESS_THAN(10000, CAS_MAX_EXPR_NODES);
    TEST_ASSERT_GREATER_THAN(0, CAS_MAX_EXPR_DEPTH);
    TEST_ASSERT_LESS_THAN(1024, CAS_MAX_EXPR_DEPTH);
}

/* --- Expression creation --- */
void test_cas_03(void)
{
    cas_expr_t *expr = cas_expr_new();
    TEST_ASSERT_NOT_NULL(expr);
    
    cas_expr_clear(expr);
    TEST_ASSERT_EQUAL(0, expr->pool_used);
    TEST_ASSERT_NULL(expr->root);
    
    cas_expr_free(expr);
}

/* --- Config validation --- */
void test_cas_04(void)
{
    #ifndef CAS_MAX_EXPR_NODES
    #error "CAS_MAX_EXPR_NODES not defined"
    #endif
    
    #ifndef CAS_MAX_EXPR_DEPTH
    #error "CAS_MAX_EXPR_DEPTH not defined"
    #endif
    
    #ifndef CAS_MAX_STR_LEN
    #error "CAS_MAX_STR_LEN not defined"
    #endif
    
    TEST_ASSERT_GREATER_THAN(0, CAS_MAX_EXPR_NODES);
    TEST_ASSERT_GREATER_THAN(0, CAS_MAX_EXPR_DEPTH);
    TEST_ASSERT_GREATER_THAN(0, CAS_MAX_STR_LEN);
    TEST_ASSERT_LESS_THAN(10000, CAS_MAX_EXPR_NODES);
    TEST_ASSERT_LESS_THAN(256, CAS_MAX_EXPR_DEPTH);
}

/* --- Node creation --- */
void test_cas_05(void)
{
    cas_expr_t *expr = cas_expr_new();
    TEST_ASSERT_NOT_NULL(expr);
    
    /* Test number node */
    cas_node_t *num = cas_node_new_number(expr, 42.5);
    TEST_ASSERT_NOT_NULL(num);
    TEST_ASSERT_EQUAL(CAS_NODE_NUMBER, num->type);
    TEST_ASSERT_EQUAL(42.5, num->value.v.d);
    
    /* Test integer node */
    cas_node_t *int_node = cas_node_new_int(expr, 42);
    TEST_ASSERT_NOT_NULL(int_node);
    TEST_ASSERT_EQUAL(CAS_NODE_NUMBER, int_node->type);
    TEST_ASSERT_EQUAL(42, int_node->value.v.i64);
    
    /* Test variable node */
    cas_node_t *var = cas_node_new_variable(expr, "x");
    TEST_ASSERT_NOT_NULL(var);
    TEST_ASSERT_EQUAL(CAS_NODE_VARIABLE, var->type);
    TEST_ASSERT_EQUAL_STRING("x", var->value.v.str);
    
    cas_expr_free(expr);
}

/* --- Expression creation --- */
void test_cas_06(void)
{
    cas_expr_t *expr = cas_expr_new();
    TEST_ASSERT_NOT_NULL(expr);
    
    cas_expr_clear(expr);
    TEST_ASSERT_EQUAL(0, expr->pool_used);
    TEST_ASSERT_NULL(expr->root);
    
    cas_expr_free(expr);
}

/* --- Basic parsing --- */
void test_cas_07(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "42", NULL);
    TEST_ASSERT_EQUAL(0, err);
    TEST_ASSERT_NOT_NULL(expr->root);
    TEST_ASSERT_EQUAL(CAS_NODE_NUMBER, expr->root->type);
    TEST_ASSERT_EQUAL(42.0, expr->root->value.v.d);
    cas_expr_free(expr);
}

void test_cas_08(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "x", NULL);
    TEST_ASSERT_EQUAL(0, err);
    TEST_ASSERT_NOT_NULL(expr->root);
    TEST_ASSERT_EQUAL(CAS_NODE_VARIABLE, expr->root->type);
    TEST_ASSERT_EQUAL_STRING("x", expr->root->value.v.str);
    cas_expr_free(expr);
}

void test_cas_09(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "2+3", NULL);
    TEST_ASSERT_EQUAL(0, err);
    TEST_ASSERT_NOT_NULL(expr->root);
    TEST_ASSERT_EQUAL(CAS_NODE_ADD, expr->root->type);
    TEST_ASSERT_EQUAL(2, expr->root->child_count);
    cas_expr_free(expr);
}

void test_cas_10(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "2*3", NULL);
    TEST_ASSERT_EQUAL(0, err);
    TEST_ASSERT_NOT_NULL(expr->root);
    TEST_ASSERT_EQUAL(CAS_NODE_MUL, expr->root->type);
    cas_expr_free(expr);
}

void test_cas_11(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "2^3", NULL);
    TEST_ASSERT_EQUAL(0, err);
    TEST_ASSERT_NOT_NULL(expr->root);
    TEST_ASSERT_EQUAL(CAS_NODE_POW, expr->root->type);
    cas_expr_free(expr);
}

/* --- Simplification --- */
void test_cas_12(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "2+3", NULL);
    TEST_ASSERT_EQUAL(0, err);
    
    cas_node_t *simplified = cas_simplify(expr, expr->root);
    TEST_ASSERT_NOT_NULL(simplified);
    TEST_ASSERT_EQUAL(CAS_NODE_NUMBER, simplified->type);
    TEST_ASSERT_EQUAL(5.0, simplified->value.v.d);
    cas_expr_free(expr);
}

void test_cas_13(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "x+0", NULL);
    TEST_ASSERT_EQUAL(0, err);
    
    cas_node_t *simplified = cas_simplify(expr, expr->root);
    TEST_ASSERT_NOT_NULL(simplified);
    TEST_ASSERT_EQUAL(CAS_NODE_VARIABLE, simplified->type);
    cas_expr_free(expr);
}

void test_cas_14(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "x*1", NULL);
    TEST_ASSERT_EQUAL(0, err);
    
    cas_node_t *simplified = cas_simplify(expr, expr->root);
    TEST_ASSERT_NOT_NULL(simplified);
    TEST_ASSERT_EQUAL(CAS_NODE_VARIABLE, simplified->type);
    cas_expr_free(expr);
}

void test_cas_15(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "x*0", NULL);
    TEST_ASSERT_EQUAL(0, err);
    
    cas_node_t *simplified = cas_simplify(expr, expr->root);
    TEST_ASSERT_NOT_NULL(simplified);
    TEST_ASSERT_EQUAL(CAS_NODE_NUMBER, simplified->type);
    TEST_ASSERT_EQUAL(0.0, simplified->value.v.d);
    cas_expr_free(expr);
}

/* --- Expansion --- */
void test_cas_16(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "(x+1)*(x+2)", NULL);
    TEST_ASSERT_EQUAL(0, err);
    
    cas_node_t *expanded = cas_expand(expr, expr->root);
    TEST_ASSERT_NOT_NULL(expanded);
    /* Should expand to x^2 + 3x + 2 */
    cas_expr_free(expr);
}

/* --- Differentiation --- */
void test_cas_17(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "5", NULL);
    TEST_ASSERT_EQUAL(0, err);
    
    cas_node_t *diff = cas_diff(expr, expr->root, "x");
    TEST_ASSERT_NOT_NULL(diff);
    TEST_ASSERT_EQUAL(CAS_NODE_NUMBER, diff->type);
    TEST_ASSERT_EQUAL(0.0, diff->value.v.d);
    cas_expr_free(expr);
}

void test_cas_18(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "x", NULL);
    TEST_ASSERT_EQUAL(0, err);
    
    cas_node_t *diff = cas_diff(expr, expr->root, "x");
    TEST_ASSERT_NOT_NULL(diff);
    TEST_ASSERT_EQUAL(CAS_NODE_NUMBER, diff->type);
    TEST_ASSERT_EQUAL(1.0, diff->value.v.d);
    cas_expr_free(expr);
}

void test_cas_19(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "5", NULL);
    TEST_ASSERT_EQUAL(0, err);
    
    cas_node_t *diff = cas_diff(expr, expr->root, "y");
    TEST_ASSERT_NOT_NULL(diff);
    TEST_ASSERT_EQUAL(CAS_NODE_NUMBER, diff->type);
    TEST_ASSERT_EQUAL(0.0, diff->value.v.d);
    cas_expr_free(expr);
}

void test_cas_20(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "x+2", NULL);
    TEST_ASSERT_EQUAL(0, err);
    
    cas_node_t *diff = cas_diff(expr, expr->root, "x");
    TEST_ASSERT_NOT_NULL(diff);
    TEST_ASSERT_EQUAL(CAS_NODE_ADD, diff->type);
    cas_expr_free(expr);
}

void test_cas_21(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "x*2", NULL);
    TEST_ASSERT_EQUAL(0, err);
    
    cas_node_t *diff = cas_diff(expr, expr->root, "x");
    TEST_ASSERT_NOT_NULL(diff);
    /* cas_diff returns the unsimplified product rule 1*2 + x*0 (CAS_NODE_ADD);
     * simplification is cas_simplify's job, not the differentiator's. */
    TEST_ASSERT_EQUAL(CAS_NODE_ADD, diff->type);
    cas_expr_free(expr);
}

void test_cas_22(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "x/2", NULL);
    TEST_ASSERT_EQUAL(0, err);
    
    cas_node_t *diff = cas_diff(expr, expr->root, "x");
    TEST_ASSERT_NOT_NULL(diff);
    TEST_ASSERT_EQUAL(CAS_NODE_DIV, diff->type);
    cas_expr_free(expr);
}

void test_cas_23(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "x^2", NULL);
    TEST_ASSERT_EQUAL(0, err);
    
    cas_node_t *diff = cas_diff(expr, expr->root, "x");
    TEST_ASSERT_NOT_NULL(diff);
    /* Should simplify to 2*x */
    cas_expr_free(expr);
}

/* --- Integration --- */
void test_cas_24(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "5", NULL);
    TEST_ASSERT_EQUAL(0, err);
    
    cas_node_t *integral = cas_integrate(expr, expr->root, "x");
    TEST_ASSERT_NOT_NULL(integral);
    /* Should be 5*x */
    cas_expr_free(expr);
}

void test_cas_25(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "x", NULL);
    TEST_ASSERT_EQUAL(0, err);
    
    cas_node_t *integral = cas_integrate(expr, expr->root, "x");
    TEST_ASSERT_NOT_NULL(integral);
    /* Should be x^2/2 */
    cas_expr_free(expr);
}

void test_cas_26(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "x+2", NULL);
    TEST_ASSERT_EQUAL(0, err);
    
    cas_node_t *integral = cas_integrate(expr, expr->root, "x");
    TEST_ASSERT_NOT_NULL(integral);
    cas_expr_free(expr);
}

void test_cas_27(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "x^2", NULL);
    TEST_ASSERT_EQUAL(0, err);
    
    cas_node_t *integral = cas_integrate(expr, expr->root, "x");
    TEST_ASSERT_NOT_NULL(integral);
    /* Should be x^3/3 */
    cas_expr_free(expr);
}

void test_cas_28(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "1/x", NULL);
    TEST_ASSERT_EQUAL(0, err);
    
    cas_node_t *integral = cas_integrate(expr, expr->root, "x");
    TEST_ASSERT_NOT_NULL(integral);
    /* Should be ln|x| */
    cas_expr_free(expr);
}

void test_cas_29(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "sin(x)", NULL);
    TEST_ASSERT_EQUAL(0, err);
    
    cas_node_t *integral = cas_integrate(expr, expr->root, "x");
    TEST_ASSERT_NOT_NULL(integral);
    /* Should be -cos(x) */
    cas_expr_free(expr);
}

void test_cas_30(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "cos(x)", NULL);
    TEST_ASSERT_EQUAL(0, err);
    
    cas_node_t *integral = cas_integrate(expr, expr->root, "x");
    TEST_ASSERT_NOT_NULL(integral);
    /* Should be sin(x) */
    cas_expr_free(expr);
}

void test_cas_31(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "exp(x)", NULL);
    TEST_ASSERT_EQUAL(0, err);
    
    cas_node_t *integral = cas_integrate(expr, expr->root, "x");
    TEST_ASSERT_NOT_NULL(integral);
    /* Should be exp(x) */
    cas_expr_free(expr);
}

/* --- Equation solving --- */
void test_cas_32(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "2*x-4=0", NULL);
    TEST_ASSERT_EQUAL(0, err);
    
    cas_node_t *solution = cas_solve(expr, expr->root, "x");
    TEST_ASSERT_NOT_NULL(solution);
    /* Should find x=2 */
    cas_expr_free(expr);
}

void test_cas_33(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "x^2-4=0", NULL);
    TEST_ASSERT_EQUAL(0, err);
    
    cas_node_t *solution = cas_solve(expr, expr->root, "x");
    TEST_ASSERT_NOT_NULL(solution);
    /* Should find x=2 and x=-2 */
    cas_expr_free(expr);
}

/* --- Series expansion --- */
void test_cas_34(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "sin(x)", NULL);
    TEST_ASSERT_EQUAL(0, err);
    
    cas_node_t *series = cas_series(expr, expr->root, "x", 0, 5);
    TEST_ASSERT_NOT_NULL(series);
    cas_expr_free(expr);
}

/* --- Evaluation --- */
void test_cas_35(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "42", NULL);
    TEST_ASSERT_EQUAL(0, err);
    
    double result;
    bool ok = cas_eval_num(expr, expr->root, &result);
    TEST_ASSERT_TRUE(ok);
    TEST_ASSERT_EQUAL(42.0, result);
    cas_expr_free(expr);
}

void test_cas_36(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "2+3*4", NULL);
    TEST_ASSERT_EQUAL(0, err);
    
    double result;
    bool ok = cas_eval_num(expr, expr->root, &result);
    TEST_ASSERT_TRUE(ok);
    TEST_ASSERT_EQUAL(14.0, result);
    cas_expr_free(expr);
}

/* --- Serialization --- */
void test_cas_37(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "x+2", NULL);
    TEST_ASSERT_EQUAL(0, err);
    
    char buf[256];
    char *result = cas_to_string(expr, expr->root, false);
    TEST_ASSERT_NOT_NULL(result);
    TEST_ASSERT_NOT_EQUAL(0, strlen(result));
    snprintf(buf, sizeof(buf), "%s", result);
    free(result);
    cas_expr_free(expr);
}

/* --- Error handling --- */
void test_cas_38(void)
{
    cas_expr_t *expr = cas_expr_new();
    char *error = NULL;
    /* Unary plus is deliberate (cas_parser.c parse_unary), so "2++3" is
     * 2 + (+3) and parses. Use a genuinely malformed expression for the error. */
    TEST_ASSERT_EQUAL(0, cas_parse(expr, "2++3", &error));
    free(error);
    error = NULL;
    cas_expr_clear(expr);
    int err = cas_parse(expr, "2+*3", &error);
    TEST_ASSERT_NOT_EQUAL(0, err);
    TEST_ASSERT_NOT_NULL(error);
    cas_expr_free(expr);
}

void test_cas_39(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "1/0", NULL);
    /* Parser may accept this, but evaluation should fail */
    if (err == 0) {
        double result;
        bool ok = cas_eval_num(expr, expr->root, &result);
        TEST_ASSERT_FALSE(ok);  /* Should fail */
    }
    cas_expr_free(expr);
}

void test_cas_40(void)
{
    cas_expr_t *expr = cas_expr_new();
    int err = cas_parse(expr, "x/0", NULL);
    TEST_ASSERT_EQUAL(0, err);  /* Parser accepts it */
    
    double result;
    bool ok = cas_eval_num(expr, expr->root, &result);
    TEST_ASSERT_FALSE(ok);  /* Evaluation should fail */
    cas_expr_free(expr);
}