/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#include "eng_order.h"

#include <stdbool.h>
#include <string.h>

enum { UNVISITED = 0, VISITING = 1, DONE = 2 };

typedef struct {
    const eng_order_node_t *nodes;
    size_t count;
    size_t *order;
    size_t written;
    eng_order_result_t *result;
    uint8_t *mark;
} ctx_t;

static size_t find(const ctx_t *ctx, const char *name)
{
    for (size_t i = 0; i < ctx->count; ++i) {
        if (ctx->result[i] != ENG_ORDER_DUPLICATE && strcmp(ctx->nodes[i].name, name) == 0) {
            return i;
        }
    }
    return ctx->count;
}

/* Depth is bounded by the number of modules, which is small (tens). */
static bool visit(ctx_t *ctx, size_t i)
{
    if (ctx->mark[i] == DONE) {
        return ctx->result[i] == ENG_ORDER_OK;
    }
    if (ctx->mark[i] == VISITING) {
        ctx->result[i] = ENG_ORDER_CYCLE;
        return false;
    }
    ctx->mark[i] = VISITING;
    bool ok = true;
    for (const char *const *dep = ctx->nodes[i].depends; dep && *dep; ++dep) {
        const size_t j = find(ctx, *dep);
        if (j == ctx->count || j == i) {
            if (j == i) {
                ctx->result[i] = ENG_ORDER_CYCLE;
            } else if (ctx->result[i] == ENG_ORDER_OK) {
                ctx->result[i] = ENG_ORDER_MISSING_DEPENDENCY;
            }
            ok = false;
            continue;
        }
        if (!visit(ctx, j)) {
            if (ctx->result[i] == ENG_ORDER_OK) {
                ctx->result[i] = ctx->result[j] == ENG_ORDER_CYCLE && ctx->mark[j] == VISITING
                                     ? ENG_ORDER_CYCLE
                                     : ENG_ORDER_MISSING_DEPENDENCY;
            }
            ok = false;
        }
    }
    ctx->mark[i] = DONE;
    if (ok && ctx->result[i] == ENG_ORDER_OK) {
        ctx->order[ctx->written++] = i;
        return true;
    }
    return false;
}

size_t eng_order_resolve(const eng_order_node_t *nodes, size_t count, size_t *order,
                         eng_order_result_t *result, uint8_t *scratch)
{
    ctx_t ctx = {
        .nodes = nodes, .count = count, .order = order, .written = 0,
        .result = result, .mark = scratch,
    };
    for (size_t i = 0; i < count; ++i) {
        result[i] = ENG_ORDER_OK;
        scratch[i] = UNVISITED;
        for (size_t k = 0; k < i; ++k) {
            if (strcmp(nodes[k].name, nodes[i].name) == 0) {
                result[i] = ENG_ORDER_DUPLICATE;
                scratch[i] = DONE;
                break;
            }
        }
    }
    for (size_t i = 0; i < count; ++i) {
        visit(&ctx, i);
    }
    return ctx.written;
}
