/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Chris <goabonga@pm.me> */

#ifndef BGPD_TOML_BRIDGE_H
#define BGPD_TOML_BRIDGE_H

#include <stddef.h>

struct json_object;

#ifdef __cplusplus
extern "C" {
#endif

/* Parses TOML text into a JSON tree the caller releases with
 * json_object_put(); NULL with a message in error. */
struct json_object *bgpd_toml_parse(const char *text, size_t length,
				    const char *path, char *error, size_t cap);

#ifdef __cplusplus
}
#endif

#endif /* BGPD_TOML_BRIDGE_H */
