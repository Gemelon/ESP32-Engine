/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * Platform-independent dependency ordering (host-testable).
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

typedef struct {
    const char *name;
    /** NULL-terminated, may be NULL. */
    const char *const *depends;
} eng_order_node_t;

typedef enum {
    ENG_ORDER_OK = 0,
    /** A listed dependency is not registered (or itself unavailable). */
    ENG_ORDER_MISSING_DEPENDENCY,
    /** The node is part of a dependency cycle. */
    ENG_ORDER_CYCLE,
    /** Another node with the same name was registered earlier. */
    ENG_ORDER_DUPLICATE,
} eng_order_result_t;

/**
 * Orders nodes so that every dependency comes before its dependents.
 *
 * @param nodes   input nodes, processed in the given order
 * @param count   number of nodes
 * @param order   output, receives indices of all ENG_ORDER_OK nodes
 * @param result  output, one result per node
 * @param scratch work buffer with `count` entries
 * @return number of indices written to `order`
 */
size_t eng_order_resolve(const eng_order_node_t *nodes, size_t count, size_t *order,
                         eng_order_result_t *result, uint8_t *scratch);
