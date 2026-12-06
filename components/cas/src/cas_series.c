/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file cas_series.c
 * @brief CAS series expansion (bounded Taylor/Maclaurin).
 *
 * Coefficients come from the ONE CAS differentiator (cas_diff_partial) and
 * are evaluated through the core numeric path (cas_eval_at + cas_eval_num).
 * No second parser and no second numeric evaluator live in this file.
 */

#include "cas.h"
#include "p4minishell_config.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <stdio.h>

/* ========================================================================
 * Factorials and derivatives (shared by the series builder)
 * ======================================================================== */

double cas_factorial(int n)
{
    if (n <= 1) return 1.0;
    double result = 1.0;
    for (int i = 2; i <= n; i++) {
        result *= i;
    }
    return result;
}

double cas_derivative_at(cas_expr_t *expr, cas_node_t *node, const char *var,
                         double point, int order)
{
    if (!expr || !node || !var || order < 0 || order > CAS_SERIES_MAX_ORDER) {
        return NAN;
    }

    /* Each coefficient is independent. Reclaim the derivative nodes after
     * evaluating it, otherwise an order-8 expansion exhausts the one node
     * pool with intermediate derivative trees. */
    int checkpoint = expr->pool_used;
    double value = 0.0;
    bool ok = false;
    cas_node_t *derived = (order > 0)
                              ? cas_diff_partial(expr, node, var, order)
                              : (cas_node_t *)node;

    if (derived) {
        cas_node_t *at_point = cas_eval_at(expr, derived, var, point);
        ok = at_point && cas_eval_num(expr, at_point, &value) && isfinite(value);
    }
    for (int i = checkpoint; i < expr->pool_used; i++) {
        cas_node_t *tmp = &expr->node_pool[i];
        if (tmp->value.type == CAS_VAL_STRING && tmp->value.v.str) {
            free(tmp->value.v.str);
            tmp->value.v.str = NULL;
        }
    }
    expr->pool_used = checkpoint;
    return ok ? value : NAN;
}

/* ========================================================================
 * One bounded Taylor term
 * ======================================================================== */

cas_node_t *cas_series_term(cas_expr_t *expr, cas_node_t *node, const char *var,
                            double point, int n)
{
    if (!expr || !node || !var || n < 0 || n > CAS_SERIES_MAX_ORDER) return NULL;

    double derivative = cas_derivative_at(expr, node, var, point, n);
    double coefficient = derivative / cas_factorial(n);
    if (!isfinite(coefficient)) return NULL;

    /* n == 0 is the constant term: (var-point)^0 is 1, emit c_0 alone. */
    if (n == 0) return cas_node_new_number(expr, coefficient);

    cas_node_t *shift = cas_node_new_binary(expr, CAS_NODE_SUB,
                                            cas_node_new_variable(expr, var),
                                            cas_node_new_number(expr, point));
    if (!shift) return NULL;

    cas_node_t *power = (n == 1)
                            ? shift
                            : cas_node_new_binary(expr, CAS_NODE_POW, shift,
                                                  cas_node_new_number(expr, (double)n));
    if (!power) return NULL;

    return cas_node_new_binary(expr, CAS_NODE_MUL,
                               cas_node_new_number(expr, coefficient), power);
}

/* ========================================================================
 * Bounded series expansion
 * ======================================================================== */

cas_node_t *cas_series(cas_expr_t *expr, cas_node_t *node, const char *var,
                       double point, int order)
{
    if (!expr || !node || !var || order <= 0) return NULL;
    if (order > CAS_SERIES_MAX_ORDER) {
        snprintf(expr->error_msg, sizeof(expr->error_msg),
                 "series: order %d exceeds cap %d", order, CAS_SERIES_MAX_ORDER);
        return NULL;
    }

    cas_node_t *sum = cas_series_term(expr, node, var, point, 0);
    if (!sum) return NULL;

    for (int n = 1; n <= order; n++) {
        cas_node_t *term = cas_series_term(expr, node, var, point, n);
        if (!term) return NULL;
        sum = cas_node_new_binary(expr, CAS_NODE_ADD, sum, term);
        if (!sum) return NULL;
    }
    return sum;
}
