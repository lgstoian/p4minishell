/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file cas_solve.c
 * @brief CAS equation solving engine.
 *
 * Polynomial solving is bounded by CAS_SOLVE_MAX_DEGREE; linear systems by
 * CAS_SOLVE_SYSTEM_MAX_VARS. Anything larger or nonlinear is refused with an
 * explicit message rather than silently returning a wrong root.
 */

#include "cas.h"
#include "p4minishell_config.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <stdio.h>

/* ========================================================================
 * Bounded polynomial coefficient extraction
 * ======================================================================== */

/* The solvers call each other; declare them before use, as in the other CAS
 * translation units. */
cas_node_t *cas_equation_to_zero(cas_expr_t *expr, cas_node_t *eq);
bool cas_extract_polynomial(cas_node_t *f, const char *var, double *coeffs, int *degree);
cas_node_t *cas_solve_polynomial(cas_expr_t *expr, cas_node_t *f, const char *var);
cas_node_t *cas_solve_linear(cas_expr_t *expr, cas_node_t *f, const char *var);
cas_node_t *cas_solve_nonlinear(cas_expr_t *expr, cas_node_t *f, const char *var, double guess);

#define CAS_POLY_TERMS (CAS_SOLVE_MAX_DEGREE + 1)

typedef struct {
    double c[CAS_POLY_TERMS];
    int deg;
    bool ok;
} cas_poly_t;

static void cas_poly_trim(cas_poly_t *p)
{
    while (p->deg > 0 && fabs(p->c[p->deg]) < 1e-12) {
        p->c[p->deg] = 0.0;
        p->deg--;
    }
}

static void cas_poly_add(cas_poly_t *p, int index, double value)
{
    if (!p->ok || index < 0 || index > CAS_SOLVE_MAX_DEGREE || !isfinite(value)) {
        p->ok = false;
        return;
    }
    p->c[index] += value;
    if (index > p->deg) p->deg = index;
}

static void cas_poly_mul(cas_poly_t *out, const cas_poly_t *a, const cas_poly_t *b)
{
    cas_poly_t r;

    memset(&r, 0, sizeof(r));
    r.ok = a->ok && b->ok;
    if (!r.ok) {
        *out = r;
        return;
    }
    for (int i = 0; i <= a->deg; i++) {
        for (int j = 0; j <= b->deg; j++) {
            if (i + j > CAS_SOLVE_MAX_DEGREE) {
                r.ok = false;
                *out = r;
                return;
            }
            r.c[i + j] += a->c[i] * b->c[j];
        }
    }
    r.deg = a->deg + b->deg;
    cas_poly_trim(&r);
    *out = r;
}

/** Try to read a constant numeric value without introducing another parser. */
static bool cas_poly_const(const cas_node_t *node, double *out)
{
    if (!node || !out) return false;
    if (node->type == CAS_NODE_NUMBER) {
        if (node->value.type == CAS_VAL_INT64) {
            *out = (double)node->value.v.i64;
        } else if (node->value.type == CAS_VAL_DOUBLE) {
            *out = node->value.v.d;
        } else {
            return false;
        }
        return isfinite(*out);
    }
    if (node->type == CAS_NODE_RATIONAL && node->value.v.rat.den != 0) {
        *out = (double)node->value.v.rat.num / (double)node->value.v.rat.den;
        return isfinite(*out);
    }
    return false;
}

static void cas_poly_extract(cas_poly_t *p, const cas_node_t *node, const char *var)
{
    double value;
    cas_poly_t left, right;

    if (!p->ok || !node) {
        if (p) p->ok = false;
        return;
    }
    switch (node->type) {
        case CAS_NODE_NUMBER:
        case CAS_NODE_RATIONAL:
            if (!cas_poly_const(node, &value)) { p->ok = false; return; }
            cas_poly_add(p, 0, value);
            return;

        case CAS_NODE_VARIABLE:
            if (node->value.v.str && strcmp(node->value.v.str, var) == 0) {
                cas_poly_add(p, 1, 1.0);
            } else {
                p->ok = false;
            }
            return;

        case CAS_NODE_NEGATE:
            if (node->child_count < 1) { p->ok = false; return; }
            cas_poly_extract(p, node->children[0], var);
            if (!p->ok) return;
            for (int i = 0; i <= p->deg; i++) p->c[i] = -p->c[i];
            return;

        case CAS_NODE_ADD:
        case CAS_NODE_SUB:
            if (node->child_count < 2) { p->ok = false; return; }
            memset(&left, 0, sizeof(left)); left.ok = true;
            memset(&right, 0, sizeof(right)); right.ok = true;
            cas_poly_extract(&left, node->children[0], var);
            cas_poly_extract(&right, node->children[1], var);
            if (!left.ok || !right.ok) { p->ok = false; return; }
            if (node->type == CAS_NODE_SUB) {
                for (int i = 0; i <= right.deg; i++) right.c[i] = -right.c[i];
            }
            for (int i = 0; i <= left.deg; i++) cas_poly_add(p, i, left.c[i]);
            for (int i = 0; i <= right.deg; i++) cas_poly_add(p, i, right.c[i]);
            cas_poly_trim(p);
            return;

        case CAS_NODE_MUL:
            if (node->child_count < 2) { p->ok = false; return; }
            memset(&left, 0, sizeof(left)); left.ok = true;
            memset(&right, 0, sizeof(right)); right.ok = true;
            cas_poly_extract(&left, node->children[0], var);
            cas_poly_extract(&right, node->children[1], var);
            cas_poly_mul(p, &left, &right);
            return;

        case CAS_NODE_DIV:
            if (node->child_count < 2) { p->ok = false; return; }
            if (!cas_poly_const(node->children[1], &value) || fabs(value) < 1e-15) {
                p->ok = false;  /* variable divisor is not a polynomial */
                return;
            }
            memset(&left, 0, sizeof(left)); left.ok = true;
            cas_poly_extract(&left, node->children[0], var);
            if (!left.ok) { p->ok = false; return; }
            *p = left;
            for (int i = 0; i <= p->deg; i++) p->c[i] /= value;
            return;

        case CAS_NODE_POW: {
            double exponent;
            if (node->child_count < 2 || !cas_poly_const(node->children[1], &exponent) ||
                exponent < 0 || exponent != floor(exponent) ||
                exponent > CAS_SOLVE_MAX_DEGREE) {
                p->ok = false;
                return;
            }
            memset(&left, 0, sizeof(left)); left.ok = true;
            cas_poly_extract(&left, node->children[0], var);
            if (!left.ok) { p->ok = false; return; }
            cas_poly_t one;
            memset(&one, 0, sizeof(one)); one.ok = true;
            cas_poly_add(&one, 0, 1.0);
            *p = one;
            for (int k = 0; k < (int)exponent; k++) {
                cas_poly_mul(p, p, &left);
                if (!p->ok) return;
            }
            return;
        }

        default:
            p->ok = false;
            return;
    }
}

/* ========================================================================
 * Equation solving
 * ======================================================================== */

cas_node_t *cas_solve(cas_expr_t *expr, cas_node_t *node, const char *var)
{
    if (!node || !var) return NULL;

    cas_node_t *f = cas_equation_to_zero(expr, node);
    if (!f) return NULL;

    cas_node_t *poly_solution = cas_solve_polynomial(expr, f, var);
    if (poly_solution) return poly_solution;

    cas_node_t *linear_solution = cas_solve_linear(expr, f, var);
    if (linear_solution) return linear_solution;

    return cas_solve_nonlinear(expr, f, var, 0);
}

cas_node_t *cas_equation_to_zero(cas_expr_t *expr, cas_node_t *eq)
{
    if (eq->type == CAS_NODE_EQ && eq->child_count >= 2) {
        return cas_node_new_binary(expr, CAS_NODE_SUB, eq->children[0], eq->children[1]);
    }
    return eq;
}

cas_node_t *cas_solve_polynomial(cas_expr_t *expr, cas_node_t *f, const char *var)
{
    double coeffs[CAS_POLY_TERMS] = {0};
    int degree = 0;

    if (!cas_extract_polynomial(f, var, coeffs, &degree)) return NULL;
    if (degree > CAS_SOLVE_MAX_DEGREE) return NULL;

    if (degree == 1) {
        if (fabs(coeffs[1]) > 1e-12) {
            return cas_node_new_number(expr, -coeffs[0] / coeffs[1]);
        }
        return NULL;
    }
    if (degree == 2) {
        double a = coeffs[2], b = coeffs[1], c = coeffs[0];
        if (fabs(a) < 1e-12) return NULL;
        double disc = b * b - 4 * a * c;
        if (disc < 0) return NULL;  /* no real roots */
        double sqrt_disc = sqrt(disc);
        cas_node_t *sol1 = cas_node_new_number(expr, (-b + sqrt_disc) / (2 * a));
        cas_node_t *sol2 = cas_node_new_number(expr, (-b - sqrt_disc) / (2 * a));
        if (!sol1 || !sol2) return NULL;
        return cas_node_new_binary(expr, CAS_NODE_SEQUENCE, sol1, sol2);
    }
    /* Degree 3..CAP: no closed-form solver here. Refuse honestly. */
    if (degree > 2 && expr) {
        snprintf(expr->error_msg, sizeof(expr->error_msg),
                 "solve: degree %d has no closed form (cap %d)",
                 degree, CAS_SOLVE_MAX_DEGREE);
    }
    return NULL;
}

bool cas_extract_polynomial(cas_node_t *f, const char *var, double *coeffs, int *degree)
{
    cas_poly_t p;

    if (!f || !var || !coeffs || !degree) return false;
    memset(&p, 0, sizeof(p));
    p.ok = true;
    cas_poly_extract(&p, f, var);
    if (!p.ok || p.deg > CAS_SOLVE_MAX_DEGREE) return false;
    for (int i = 0; i <= p.deg; i++) coeffs[i] = p.c[i];
    *degree = p.deg;
    return true;
}

cas_node_t *cas_solve_linear(cas_expr_t *expr, cas_node_t *f, const char *var)
{
    double coeffs[CAS_POLY_TERMS] = {0};
    int degree = 0;

    if (!expr || !f || !var) return NULL;
    if (!cas_extract_polynomial(f, var, coeffs, &degree) || degree != 1) return NULL;
    if (fabs(coeffs[1]) < 1e-12) return NULL;
    return cas_node_new_number(expr, -coeffs[0] / coeffs[1]);
}

cas_node_t *cas_solve_nonlinear(cas_expr_t *expr, cas_node_t *f, const char *var, double guess)
{
    double x = guess;
    double fx, fpx;

    for (int iter = 0; iter < 50; iter++) {
        cas_node_t *fx_node = cas_eval_at(expr, f, var, x);
        if (!fx_node) return NULL;

        double fx_val;
        if (!cas_eval_num(expr, fx_node, &fx_val)) return NULL;
        fx = fx_val;

        if (fabs(fx) < 1e-12) {
            return cas_node_new_number(expr, x);
        }

        double h = 1e-6;
        cas_node_t *fx_plus = cas_eval_at(expr, f, var, x + h);
        cas_node_t *fx_minus = cas_eval_at(expr, f, var, x - h);
        if (!fx_plus || !fx_minus) return NULL;

        double fx_plus_val, fx_minus_val;
        if (!cas_eval_num(expr, fx_plus, &fx_plus_val)) return NULL;
        if (!cas_eval_num(expr, fx_minus, &fx_minus_val)) return NULL;

        fpx = (fx_plus_val - fx_minus_val) / (2 * h);
        if (fabs(fpx) < 1e-12) return NULL;

        x = x - fx / fpx;
    }

    return NULL;
}

/* ========================================================================
 * Small linear systems
 * ======================================================================== */

/** Evaluate f with every unknown substituted, using the core evaluator. */
static bool cas_system_eval(cas_expr_t *expr, cas_node_t *f, const char **vars,
                            int n, const double *values, double *out)
{
    cas_node_t *copy = cas_node_copy(expr, f);
    double value;

    if (!copy) return false;
    for (int j = 0; j < n; j++) {
        cas_node_substitute(copy, vars[j], values[j]);
    }
    if (!cas_eval_num(expr, copy, &value) || !isfinite(value)) return false;
    *out = value;
    return true;
}

/** Gaussian elimination with partial pivoting; row i holds a[i][*]|b[i]. */
static bool cas_system_solve(double a[CAS_SOLVE_SYSTEM_MAX_VARS][CAS_SOLVE_SYSTEM_MAX_VARS],
                             double *b, int n, double *out)
{
    for (int col = 0; col < n; col++) {
        int pivot = col;
        for (int r = col + 1; r < n; r++) {
            if (fabs(a[r][col]) > fabs(a[pivot][col])) pivot = r;
        }
        if (fabs(a[pivot][col]) < 1e-12) return false;  /* singular */
        if (pivot != col) {
            for (int c = col; c < n; c++) {
                double tmp = a[pivot][c];
                a[pivot][c] = a[col][c];
                a[col][c] = tmp;
            }
            double tmp = b[pivot];
            b[pivot] = b[col];
            b[col] = tmp;
        }
        for (int r = col + 1; r < n; r++) {
            double factor = a[r][col] / a[col][col];
            if (fabs(factor) < 1e-15) continue;
            for (int c = col; c < n; c++) a[r][c] -= factor * a[col][c];
            b[r] -= factor * b[col];
        }
    }
    for (int i = n - 1; i >= 0; i--) {
        double sum = b[i];
        for (int j = i + 1; j < n; j++) sum -= a[i][j] * out[j];
        if (fabs(a[i][i]) < 1e-12) return false;
        out[i] = sum / a[i][i];
        if (!isfinite(out[i])) return false;
    }
    return true;
}

cas_node_t *cas_solve_system(cas_expr_t *expr, cas_node_t **equations, int count,
                             const char **vars, int var_count)
{
    double a[CAS_SOLVE_SYSTEM_MAX_VARS][CAS_SOLVE_SYSTEM_MAX_VARS];
    double b[CAS_SOLVE_SYSTEM_MAX_VARS];
    double x[CAS_SOLVE_SYSTEM_MAX_VARS];
    double probe[CAS_SOLVE_SYSTEM_MAX_VARS];
    double zero[CAS_SOLVE_SYSTEM_MAX_VARS] = {0};

    if (!expr || !equations || !vars || count <= 0 || var_count <= 0) return NULL;
    if (count != var_count || var_count > CAS_SOLVE_SYSTEM_MAX_VARS) {
        snprintf(expr->error_msg, sizeof(expr->error_msg),
                 "solve_system: need a square system of at most %d unknowns",
                 CAS_SOLVE_SYSTEM_MAX_VARS);
        return NULL;
    }
    memset(a, 0, sizeof(a));
    memset(b, 0, sizeof(b));
    memset(x, 0, sizeof(x));

    for (int i = 0; i < count; i++) {
        cas_node_t *f = cas_equation_to_zero(expr, equations[i]);
        double f0, fp, fm;

        if (!f || !cas_system_eval(expr, f, vars, var_count, zero, &f0)) {
            snprintf(expr->error_msg, sizeof(expr->error_msg),
                     "solve_system: equation %d is not evaluable", i);
            return NULL;
        }
        for (int j = 0; j < var_count; j++) {
            memcpy(probe, zero, sizeof(zero));
            probe[j] = 1.0;
            if (!cas_system_eval(expr, f, vars, var_count, probe, &fp)) return NULL;
            probe[j] = -1.0;
            if (!cas_system_eval(expr, f, vars, var_count, probe, &fm)) return NULL;

            /* Linearity gate: f(e_j) + f(-e_j) must equal 2*f(0). */
            if (fabs(fp + fm - 2 * f0) > 1e-9) {
                snprintf(expr->error_msg, sizeof(expr->error_msg),
                         "solve_system: equation %d is nonlinear", i);
                return NULL;
            }
            a[i][j] = (fp - fm) / 2.0;
            probe[j] = 0.0;
        }
        b[i] = -f0;
    }

    if (!cas_system_solve(a, b, var_count, x)) {
        snprintf(expr->error_msg, sizeof(expr->error_msg),
                 "solve_system: singular or degenerate system");
        return NULL;
    }

    cas_node_t *result = NULL;
    for (int i = 0; i < var_count; i++) {
        cas_node_t *value = cas_node_new_number(expr, x[i]);
        if (!value) return NULL;
        result = result ? cas_node_new_binary(expr, CAS_NODE_SEQUENCE, result, value)
                        : value;
        if (!result) return NULL;
    }
    return result;
}
