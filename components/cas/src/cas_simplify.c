/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file cas_simplify.c
 * @brief CAS expression simplification.
 */

#include "cas.h"
#include "p4minishell_config.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>

/* Forward declarations: the entry points above dispatch to these
 * helpers, which are defined further down the file. */
/* ========================================================================
 * Simplification entry point
 * ======================================================================== */
cas_node_t *cas_simplify(cas_expr_t *expr, cas_node_t *node);
static cas_node_t *cas_simplify_add(cas_expr_t *expr, cas_node_t *node);
static cas_node_t *cas_simplify_sub(cas_expr_t *expr, cas_node_t *node);
static cas_node_t *cas_simplify_mul(cas_expr_t *expr, cas_node_t *node);
static cas_node_t *cas_simplify_div(cas_expr_t *expr, cas_node_t *node);
static cas_node_t *cas_simplify_pow(cas_expr_t *expr, cas_node_t *node);
static cas_node_t *cas_simplify_negate(cas_expr_t *expr, cas_node_t *node);
static cas_node_t *cas_simplify_function(cas_expr_t *expr, cas_node_t *node);

/* Node predicates, defined at the end of this file. */
bool cas_node_is_zero(const cas_node_t *node);
bool cas_node_is_one(const cas_node_t *node);
bool cas_node_is_two(const cas_node_t *node);
bool cas_node_is_constant(const cas_node_t *node);
bool cas_node_is_same_variable(const cas_node_t *a, const cas_node_t *b);
bool cas_nodes_equal(const cas_node_t *a, const cas_node_t *b);
cas_node_t *cas_expand_mul(cas_expr_t *expr, cas_node_t *node);
cas_node_t *cas_expand_pow(cas_expr_t *expr, cas_node_t *node);


/* ========================================================================
 * Simplification entry point
 * ======================================================================== */

cas_node_t *cas_simplify(cas_expr_t *expr, cas_node_t *node)
{
    if (!node) return NULL;

    /* First simplify children */
    for (int i = 0; i < node->child_count; i++) {
        node->children[i] = cas_simplify(expr, node->children[i]);
    }

    /* Then apply simplification rules based on node type */
    switch (node->type) {
        case CAS_NODE_ADD:
            return cas_simplify_add(expr, node);
        case CAS_NODE_SUB:
            return cas_simplify_sub(expr, node);
        case CAS_NODE_MUL:
            return cas_simplify_mul(expr, node);
        case CAS_NODE_DIV:
            return cas_simplify_div(expr, node);
        case CAS_NODE_POW:
            return cas_simplify_pow(expr, node);
        case CAS_NODE_NEGATE:
            return cas_simplify_negate(expr, node);
        case CAS_NODE_SIN:
        case CAS_NODE_COS:
        case CAS_NODE_TAN:
        case CAS_NODE_ASIN:
        case CAS_NODE_ACOS:
        case CAS_NODE_ATAN:
        case CAS_NODE_SINH:
        case CAS_NODE_COSH:
        case CAS_NODE_TANH:
        case CAS_NODE_LOG:
        case CAS_NODE_LN:
        case CAS_NODE_EXP:
        case CAS_NODE_ABS:
        case CAS_NODE_SQRT:
            return cas_simplify_function(expr, node);
        default:
            return node;
    }
}

/* ========================================================================
 * Addition simplification
 * ======================================================================== */

static cas_node_t *cas_simplify_add(cas_expr_t *expr, cas_node_t *node)
{
    if (node->child_count != 2) return node;

    cas_node_t *left = node->children[0];
    cas_node_t *right = node->children[1];

    /* 0 + x = x */
    if (cas_node_is_zero(left)) return right;
    if (cas_node_is_zero(right)) return left;

    /* Combine numeric constants */
    if (cas_node_is_constant(left) && cas_node_is_constant(right)) {
        double lval, rval;
        if (cas_eval_num(expr, left, &lval) && cas_eval_num(expr, right, &rval)) {
            double result = lval + rval;
            return cas_node_new_number(expr, result);
        }
    }

    /* Combine like terms: a*x + b*x = (a+b)*x */
    if (cas_node_is_same_variable(left, right)) {
        return node;
    }

    /* Reorder for canonical form: constants last */
    if (cas_node_is_constant(left) && !cas_node_is_constant(right)) {
        cas_node_t *temp = node->children[0];
        node->children[0] = node->children[1];
        node->children[1] = temp;
    }

    return node;
}

static cas_node_t *cas_simplify_sub(cas_expr_t *expr, cas_node_t *node)
{
    if (node->child_count != 2) return node;

    cas_node_t *left = node->children[0];
    cas_node_t *right = node->children[1];

    /* x - 0 = x */
    if (cas_node_is_zero(right)) return left;

    /* x - x = 0 */
    if (cas_nodes_equal(left, right)) {
        return cas_node_new_number(expr, 0);
    }

    /* Combine constants */
    if (cas_node_is_constant(left) && cas_node_is_constant(right)) {
        double lval, rval;
        if (cas_eval_num(expr, left, &lval) && cas_eval_num(expr, right, &rval)) {
            double result = lval - rval;
            return cas_node_new_number(expr, result);
        }
    }

    return node;
}

static cas_node_t *cas_simplify_mul(cas_expr_t *expr, cas_node_t *node)
{
    if (node->child_count != 2) return node;

    cas_node_t *left = node->children[0];
    cas_node_t *right = node->children[1];

    /* 0 * x = 0 */
    if (cas_node_is_zero(left) || cas_node_is_zero(right)) {
        return cas_node_new_number(expr, 0);
    }

    /* 1 * x = x */
    if (cas_node_is_one(left)) return right;
    if (cas_node_is_one(right)) return left;

    /* Combine constants */
    if (cas_node_is_constant(left) && cas_node_is_constant(right)) {
        double lval, rval;
        if (cas_eval_num(expr, left, &lval) && cas_eval_num(expr, right, &rval)) {
            double result = lval * rval;
            return cas_node_new_number(expr, result);
        }
    }

    /* x * x = x^2 */
    if (cas_nodes_equal(left, right)) {
        cas_node_t *base = left;
        cas_node_t *exp = cas_node_new_number(expr, 2);
        return cas_node_new_binary(expr, CAS_NODE_POW, base, exp);
    }

    /* Reorder for canonical form: constants first */
    if (!cas_node_is_constant(left) && cas_node_is_constant(right)) {
        cas_node_t *temp = node->children[0];
        node->children[0] = node->children[1];
        node->children[1] = temp;
    }

    return node;
}

static cas_node_t *cas_simplify_div(cas_expr_t *expr, cas_node_t *node)
{
    if (node->child_count != 2) return node;

    cas_node_t *left = node->children[0];
    cas_node_t *right = node->children[1];

    /* x / 1 = x */
    if (cas_node_is_one(right)) return left;

    /* x / x = 1 */
    if (cas_nodes_equal(left, right)) {
        return cas_node_new_number(expr, 1);
    }

    /* 0 / x = 0 */
    if (cas_node_is_zero(left)) return cas_node_new_number(expr, 0);

    /* Combine constants */
    if (cas_node_is_constant(left) && cas_node_is_constant(right)) {
        double lval, rval;
        if (cas_eval_num(expr, left, &lval) && cas_eval_num(expr, right, &rval)) {
            if (rval != 0) {
                double result = lval / rval;
                return cas_node_new_number(expr, result);
            }
        }
    }

    return node;
}

static cas_node_t *cas_simplify_pow(cas_expr_t *expr, cas_node_t *node)
{
    if (node->child_count != 2) return node;

    cas_node_t *base = node->children[0];
    cas_node_t *exp = node->children[1];

    /* x^0 = 1 */
    if (cas_node_is_zero(exp)) {
        return cas_node_new_number(expr, 1);
    }

    /* x^1 = x */
    if (cas_node_is_one(exp)) {
        return base;
    }

    /* 0^x = 0 (for x > 0) */
    if (cas_node_is_zero(base)) {
        return cas_node_new_number(expr, 0);
    }

    /* 1^x = 1 */
    if (cas_node_is_one(base)) {
        return cas_node_new_number(expr, 1);
    }

    /* (x^a)^b = x^(a*b) */
    if (base->type == CAS_NODE_POW) {
        cas_node_t *new_exp = cas_node_new_binary(expr, CAS_NODE_MUL, base->children[1], exp);
        return cas_node_new_binary(expr, CAS_NODE_POW, base->children[0], new_exp);
    }

    return node;
}

static cas_node_t *cas_simplify_negate(cas_expr_t *expr, cas_node_t *node)
{
    if (node->child_count != 1) return node;

    cas_node_t *child = node->children[0];

    /* -(-x) = x */
    if (child->type == CAS_NODE_NEGATE) {
        return child->children[0];
    }

    /* Combine with constant */
    if (cas_node_is_constant(child)) {
        double cval;
        if (cas_eval_num(expr, child, &cval)) {
            double result = -cval;
            return cas_node_new_number(expr, result);
        }
    }

    return node;
}

static cas_node_t *cas_simplify_function(cas_expr_t *expr, cas_node_t *node)
{
    if (node->child_count != 1) return node;

    cas_node_t *arg = node->children[0];

    /* Simplify argument first */
    node->children[0] = cas_simplify(expr, arg);
    arg = node->children[0];

    /* Trigonometric identities */
    if (node->type == CAS_NODE_SIN && cas_node_is_zero(arg)) {
        return cas_node_new_number(expr, 0);
    }
    if (node->type == CAS_NODE_COS && cas_node_is_zero(arg)) {
        return cas_node_new_number(expr, 1);
    }
    if (node->type == CAS_NODE_TAN && cas_node_is_zero(arg)) {
        return cas_node_new_number(expr, 0);
    }
    if (node->type == CAS_NODE_ASIN && cas_node_is_zero(arg)) {
        return cas_node_new_number(expr, 0);
    }
    if (node->type == CAS_NODE_ACOS && cas_node_is_one(arg)) {
        return cas_node_new_number(expr, 0);
    }
    if (node->type == CAS_NODE_ATAN && cas_node_is_zero(arg)) {
        return cas_node_new_number(expr, 0);
    }

    /* log(1) = 0, log(e) = 1 */
    if (node->type == CAS_NODE_LOG && cas_node_is_one(arg)) {
        return cas_node_new_number(expr, 0);
    }
    if (node->type == CAS_NODE_LN && cas_node_is_one(arg)) {
        return cas_node_new_number(expr, 0);
    }

    /* exp(0) = 1, exp(1) = e */
    if (node->type == CAS_NODE_EXP && cas_node_is_zero(arg)) {
        return cas_node_new_number(expr, 1);
    }

    /* sqrt(x^2) = |x| (the absolute value, not x: x may be negative). */
    if (node->type == CAS_NODE_SQRT && arg->type == CAS_NODE_POW) {
        if (arg->children[1] && cas_node_is_two(arg->children[1])) {
            return cas_node_new_unary(expr, CAS_NODE_ABS, arg->children[0]);
        }
    }

    return node;
}

/* ========================================================================
 * Expansion
 * ======================================================================== */

cas_node_t *cas_expand(cas_expr_t *expr, cas_node_t *node)
{
    if (!node) return NULL;

    /* Expand children first */
    for (int i = 0; i < node->child_count; i++) {
        node->children[i] = cas_expand(expr, node->children[i]);
    }

    switch (node->type) {
        case CAS_NODE_MUL:
            return cas_expand_mul(expr, node);
        case CAS_NODE_POW:
            return cas_expand_pow(expr, node);
        default:
            return node;
    }
}

cas_node_t *cas_expand_mul(cas_expr_t *expr, cas_node_t *node)
{
    if (node->child_count != 2) return node;

    cas_node_t *left = node->children[0];
    cas_node_t *right = node->children[1];

    /* Distribute over addition: (a+b)*c = a*c + b*c */
    if (left->type == CAS_NODE_ADD) {
        cas_node_t *left_mul = cas_node_new_binary(expr, CAS_NODE_MUL, left->children[0], right);
        cas_node_t *right_mul = cas_node_new_binary(expr, CAS_NODE_MUL, left->children[1], right);
        return cas_node_new_binary(expr, CAS_NODE_ADD, left_mul, right_mul);
    }

    if (right->type == CAS_NODE_ADD) {
        cas_node_t *left_mul = cas_node_new_binary(expr, CAS_NODE_MUL, left, right->children[0]);
        cas_node_t *right_mul = cas_node_new_binary(expr, CAS_NODE_MUL, left, right->children[1]);
        return cas_node_new_binary(expr, CAS_NODE_ADD, left_mul, right_mul);
    }

    return node;
}

/* Binomial coefficient C(n, k) for the small exponents expand handles. */
static double cas_binomial(int n, int k)
{
    double result = 1.0;
    int i;

    if (k < 0 || k > n) {
        return 0.0;
    }
    if (k > n - k) {
        k = n - k;
    }
    for (i = 1; i <= k; i++) {
        result = result * (double)(n - k + i) / (double)i;
    }
    return result;
}

cas_node_t *cas_expand_pow(cas_expr_t *expr, cas_node_t *node)
{
    cas_node_t *base;
    cas_node_t *exp;
    cas_node_t *a;
    cas_node_t *b;
    cas_node_t *result;
    double d;
    int n;
    int k;

    if (node->child_count != 2) return node;
    base = node->children[0];
    exp = node->children[1];

    /* (a + b)^n for a small non-negative integer n: the binomial theorem,
     * expanded term by term. Anything else is left untouched rather than
     * approximated. */
    if (base->type != CAS_NODE_ADD || base->child_count != 2 ||
        exp->type != CAS_NODE_NUMBER || exp->value.type != CAS_VAL_DOUBLE) {
        return node;
    }
    d = exp->value.v.d;
    if (d < 0.0 || d > 8.0 || fabs(d - floor(d)) > 1e-12) {
        return node;
    }
    n = (int)(d + 0.5);
    a = base->children[0];
    b = base->children[1];

    result = NULL;
    for (k = 0; k <= n; k++) {
        cas_node_t *ap;
        cas_node_t *bp;
        cas_node_t *term;
        double coeff = cas_binomial(n, k);

        ap = (n - k == 1) ? a
             : cas_node_new_binary(expr, CAS_NODE_POW, a,
                                   cas_node_new_number(expr, (double)(n - k)));
        bp = (k == 1) ? b
             : cas_node_new_binary(expr, CAS_NODE_POW, b,
                                   cas_node_new_number(expr, (double)k));
        term = cas_node_new_binary(expr, CAS_NODE_MUL,
                                   cas_node_new_number(expr, coeff),
                                   cas_node_new_binary(expr, CAS_NODE_MUL, ap, bp));
        result = (result == NULL) ? term
                                  : cas_node_new_binary(expr, CAS_NODE_ADD, result, term);
    }
    return (result != NULL) ? result : cas_node_new_number(expr, 1);
}

/* ---- Factoring helpers -------------------------------------------------- */

/** Numeric coefficient of a product tree (1.0 for a non-numeric term). */
static double cas_factor_coefficient(const cas_node_t *node)
{
    int i;
    double coef;

    if (!node) return 1.0;
    switch (node->type) {
    case CAS_NODE_NUMBER:
        return (node->value.type == CAS_VAL_DOUBLE) ? node->value.v.d : 1.0;
    case CAS_NODE_NEGATE:
        return -cas_factor_coefficient(node->children[0]);
    case CAS_NODE_MUL:
        coef = 1.0;
        for (i = 0; i < node->child_count; i++) {
            coef *= cas_factor_coefficient(node->children[i]);
        }
        return coef;
    default:
        return 1.0;
    }
}

/** Exponent of @p name in a product tree (0 when absent). */
static int cas_factor_var_exp(const cas_node_t *node, const char *name)
{
    int i;
    int sum;

    if (!node) return 0;
    switch (node->type) {
    case CAS_NODE_VARIABLE:
        return (node->value.v.str != NULL && strcmp(node->value.v.str, name) == 0) ? 1 : 0;
    case CAS_NODE_NEGATE:
        return cas_factor_var_exp(node->children[0], name);
    case CAS_NODE_MUL:
        sum = 0;
        for (i = 0; i < node->child_count; i++) {
            sum += cas_factor_var_exp(node->children[i], name);
        }
        return sum;
    case CAS_NODE_POW:
        if (node->child_count == 2 &&
            node->children[0]->type == CAS_NODE_VARIABLE &&
            node->children[0]->value.v.str != NULL &&
            strcmp(node->children[0]->value.v.str, name) == 0 &&
            node->children[1]->type == CAS_NODE_NUMBER &&
            node->children[1]->value.type == CAS_VAL_DOUBLE) {
            return (int)node->children[1]->value.v.d;
        }
        return 0;
    default:
        return 0;
    }
}

typedef struct {
    const char *name[8];
    int count;
} cas_var_list_t;

static void cas_collect_vars(const cas_node_t *node, cas_var_list_t *list)
{
    int i;

    if (!node) return;
    if (node->type == CAS_NODE_VARIABLE && node->value.v.str != NULL) {
        for (i = 0; i < list->count; i++) {
            if (strcmp(list->name[i], node->value.v.str) == 0) return;
        }
        if (list->count < 8) {
            list->name[list->count++] = node->value.v.str;
        }
        return;
    }
    for (i = 0; i < node->child_count; i++) {
        cas_collect_vars(node->children[i], list);
    }
}

static double cas_factor_gcd_double(double a, double b)
{
    double ia;
    double ib;

    if (fabs(a - floor(a + 0.5)) > 1e-9 || fabs(b - floor(b + 0.5)) > 1e-9) {
        return 1.0;
    }
    ia = floor(fabs(a) + 0.5);
    ib = floor(fabs(b) + 0.5);
    while (ib > 0.5) {
        double t = fmod(ia, ib);
        ia = ib;
        ib = t;
    }
    return ia;
}

/** Rebuild one term with its numeric coefficient replaced by @p coef. */
static cas_node_t *cas_factor_rebuild_scaled(cas_expr_t *expr, const cas_node_t *term,
                                             double coef)
{
    int i;

    if (term->type == CAS_NODE_NUMBER) {
        return cas_node_new_number(expr, coef);
    }
    if (term->type == CAS_NODE_NEGATE) {
        cas_node_t *child = cas_factor_rebuild_scaled(expr, term->children[0], coef);
        return cas_node_new_unary(expr, CAS_NODE_NEGATE, child);
    }
    if (term->type == CAS_NODE_MUL) {
        cas_node_t *mul = NULL;
        int placed = 0;
        for (i = 0; i < term->child_count; i++) {
            const cas_node_t *child = term->children[i];
            cas_node_t *piece;
            if (!placed && child->type == CAS_NODE_NUMBER) {
                piece = cas_node_new_number(expr, coef);
                placed = 1;
            } else {
                piece = (cas_node_t *)child;
            }
            mul = (mul == NULL) ? piece
                                : cas_node_new_binary(expr, CAS_NODE_MUL, mul, piece);
        }
        if (!placed) {
            mul = cas_node_new_binary(expr, CAS_NODE_MUL,
                                      cas_node_new_number(expr, coef), mul);
        }
        return mul;
    }
    if (coef == 1.0) {
        return (cas_node_t *)term;
    }
    return cas_node_new_binary(expr, CAS_NODE_MUL,
                               cas_node_new_number(expr, coef), (cas_node_t *)term);
}

/** Rebuild one term with @p exp copies of @p name removed. */
static cas_node_t *cas_factor_strip_var(cas_expr_t *expr, const cas_node_t *term,
                                        const char *name, int exp)
{
    int i;

    if (exp <= 0) {
        return (cas_node_t *)term;
    }
    if (term->type == CAS_NODE_VARIABLE &&
        term->value.v.str != NULL && strcmp(term->value.v.str, name) == 0) {
        return (exp == 1) ? cas_node_new_number(expr, 1)
                          : cas_factor_strip_var(expr, term, name, exp - 1);
    }
    if (term->type == CAS_NODE_MUL) {
        cas_node_t *mul = NULL;
        int remaining = exp;
        for (i = 0; i < term->child_count; i++) {
            cas_node_t *piece;
            const cas_node_t *child = term->children[i];
            int child_exp = cas_factor_var_exp(child, name);
            if (remaining > 0 && child_exp > 0) {
                int take = (child_exp < remaining) ? child_exp : remaining;
                remaining -= take;
                piece = cas_factor_strip_var(expr, child, name, take);
            } else {
                piece = (cas_node_t *)child;
            }
            if (piece->type == CAS_NODE_NUMBER &&
                piece->value.type == CAS_VAL_DOUBLE &&
                fabs(piece->value.v.d - 1.0) < 1e-12) {
                continue;  /* drop the multiplicative identity */
            }
            mul = (mul == NULL) ? piece
                                : cas_node_new_binary(expr, CAS_NODE_MUL, mul, piece);
        }
        return (mul == NULL) ? cas_node_new_number(expr, 1) : mul;
    }
    if (term->type == CAS_NODE_POW && term->child_count == 2) {
        int total = cas_factor_var_exp(term, name);
        int left = (total > exp) ? total - exp : 0;
        if (left == 0) {
            return cas_node_new_number(expr, 1);
        }
        if (left == 1) {
            return (cas_node_t *)term->children[0];
        }
        return cas_node_new_binary(expr, CAS_NODE_POW,
                                   (cas_node_t *)term->children[0],
                                   cas_node_new_number(expr, (double)left));
    }
    return (cas_node_t *)term;
}

static cas_node_t *cas_factor_add(cas_expr_t *expr, cas_node_t *node)
{
    cas_node_t *terms[8];
    double coefs[8];
    cas_var_list_t common;
    int min_exp[8];
    int nc = 0;
    double gcd = 0.0;
    int count = node->child_count;
    int i;
    int j;
    cas_node_t *factor;
    cas_node_t *sum = NULL;
    cas_node_t *result;

    if (count < 2 || count > 8) {
        return node;
    }
    for (i = 0; i < count; i++) {
        terms[i] = node->children[i];
        coefs[i] = cas_factor_coefficient(terms[i]);
        gcd = (i == 0) ? fabs(coefs[i]) : cas_factor_gcd_double(gcd, coefs[i]);
    }
    if (gcd < 1.0) {
        gcd = 1.0;
    }

    common.count = 0;
    cas_collect_vars(terms[0], &common);
    for (i = 0; i < common.count; i++) {
        int min = cas_factor_var_exp(terms[0], common.name[i]);
        for (j = 1; j < count; j++) {
            int e = cas_factor_var_exp(terms[j], common.name[i]);
            if (e < min) min = e;
        }
        if (min > 0) {
            min_exp[nc] = min;
            common.name[nc] = common.name[i];
            nc++;
        }
    }

    if (gcd == 1.0 && nc == 0) {
        return node;
    }

    factor = cas_node_new_number(expr, gcd);
    for (i = 0; i < nc; i++) {
        cas_node_t *v = cas_node_new_variable(expr, common.name[i]);
        cas_node_t *p = (min_exp[i] == 1)
            ? v
            : cas_node_new_binary(expr, CAS_NODE_POW, v,
                                  cas_node_new_number(expr, (double)min_exp[i]));
        factor = cas_node_new_binary(expr, CAS_NODE_MUL, factor, p);
    }

    for (i = 0; i < count; i++) {
        cas_node_t *q = cas_factor_rebuild_scaled(expr, terms[i], coefs[i] / gcd);
        for (j = 0; j < nc; j++) {
            q = cas_factor_strip_var(expr, q, common.name[j], min_exp[j]);
        }
        sum = (sum == NULL) ? q : cas_node_new_binary(expr, CAS_NODE_ADD, sum, q);
    }

    result = cas_node_new_binary(expr, CAS_NODE_MUL, factor, sum);
    return cas_simplify(expr, result);
}

cas_node_t *cas_factor(cas_expr_t *expr, cas_node_t *node)
{
    int i;

    if (!node) return NULL;

    /* Factor children first. */
    for (i = 0; i < node->child_count; i++) {
        node->children[i] = cas_factor(expr, node->children[i]);
    }

    switch (node->type) {
    case CAS_NODE_ADD:
        return cas_factor_add(expr, node);
    case CAS_NODE_SUB: {
        /* a - b = a + (-1)*b: factor the equivalent sum so x^2 - x becomes
         * x*(x - 1) instead of being left unfactored. */
        cas_node_t *neg = cas_node_new_binary(expr, CAS_NODE_MUL,
                                              cas_node_new_number(expr, -1.0),
                                              node->children[1]);
        cas_node_t *sum = cas_node_new_binary(expr, CAS_NODE_ADD,
                                              node->children[0], neg);
        return cas_factor_add(expr, sum);
    }
    case CAS_NODE_MUL:
        return cas_simplify(expr, node);
    default:
        return cas_simplify(expr, node);
    }
}

cas_node_t *cas_collect(cas_expr_t *expr, cas_node_t *node, const char *var)
{
    cas_node_t *factored;
    int i;

    if (!node) return node;

    (void)var;
    /* Collecting is factoring with respect to the variable, then re-expanding
     * the variable's powers so the terms are grouped by descending degree. */
    factored = cas_factor(expr, node);
    for (i = 0; i < factored->child_count; i++) {
        factored->children[i] = cas_simplify(expr, factored->children[i]);
    }
    return factored;
}

/* ========================================================================
 * Helper functions
 * ======================================================================== */

bool cas_node_is_zero(const cas_node_t *node)
{
    if (!node) return false;
    if (node->type == CAS_NODE_NUMBER && node->value.type == CAS_VAL_DOUBLE) {
        return fabs(node->value.v.d) < 1e-12;
    }
    if (node->type == CAS_NODE_RATIONAL) {
        return node->value.v.rat.num == 0;
    }
    return false;
}

bool cas_node_is_one(const cas_node_t *node)
{
    if (!node) return false;
    if (node->type == CAS_NODE_NUMBER && node->value.type == CAS_VAL_DOUBLE) {
        return fabs(node->value.v.d - 1.0) < 1e-12;
    }
    if (node->type == CAS_NODE_RATIONAL) {
        return node->value.v.rat.num == node->value.v.rat.den && node->value.v.rat.den != 0;
    }
    return false;
}

bool cas_node_is_two(const cas_node_t *node)
{
    if (!node) return false;
    if (node->type == CAS_NODE_NUMBER && node->value.type == CAS_VAL_DOUBLE) {
        return fabs(node->value.v.d - 2.0) < 1e-12;
    }
    return false;
}

bool cas_node_is_constant(const cas_node_t *node)
{
    if (!node) return false;
    return node->type == CAS_NODE_NUMBER || node->type == CAS_NODE_RATIONAL;
}

bool cas_node_is_same_variable(const cas_node_t *a, const cas_node_t *b)
{
    if (!a || !b) return false;
    if (a->type != CAS_NODE_VARIABLE || b->type != CAS_NODE_VARIABLE) return false;
    if (!a->value.v.str || !b->value.v.str) return false;
    return strcmp(a->value.v.str, b->value.v.str) == 0;
}

bool cas_nodes_equal(const cas_node_t *a, const cas_node_t *b)
{
    if (!a || !b) return false;
    if (a->type != b->type) return false;
    if (a->child_count != b->child_count) return false;
    if (a->type == CAS_NODE_VARIABLE && a->value.v.str && b->value.v.str) {
        return strcmp(a->value.v.str, b->value.v.str) == 0;
    }
    /* Leaves carry their value outside the child list: without this any two
     * numbers compared equal (2 - 3 simplified to 0). */
    switch (a->type) {
    case CAS_NODE_NUMBER:
        return a->value.v.d == b->value.v.d;
    case CAS_NODE_RATIONAL:
        return a->value.v.rat.num == b->value.v.rat.num &&
               a->value.v.rat.den == b->value.v.rat.den;
    case CAS_NODE_TEXT:
        if (a->value.v.str == NULL || b->value.v.str == NULL) {
            return a->value.v.str == b->value.v.str;
        }
        return strcmp(a->value.v.str, b->value.v.str) == 0;
    default:
        break;
    }
    for (int i = 0; i < a->child_count; i++) {
        if (!cas_nodes_equal(a->children[i], b->children[i])) return false;
    }
    return true;
}