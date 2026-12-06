/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file browser_verdict.h
 * @brief Forwarding header: the browser open verdict contract now lives with
 *        the browser engine (components/browser/include/browser_verdict.h).
 *
 * The 12-line `browser.open.*` contract is shared by the engine and the one
 * command front door, so it moved with the engine. This path stays so existing
 * `#include "browser_verdict.h"` spellings keep resolving; it adds no second
 * implementation.
 */
#ifndef P4MINISHELL_BROWSER_VERDICT_H
#define P4MINISHELL_BROWSER_VERDICT_H

#include "../browser/include/browser_verdict.h"

#endif /* P4MINISHELL_BROWSER_VERDICT_H */
