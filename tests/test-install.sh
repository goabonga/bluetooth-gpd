#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Chris <goabonga@pm.me>

# Stage `make install` and check that it ships the programs and the manual
# pages, and that `make uninstall` removes everything.
set -eu
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
make --no-print-directory install DESTDIR="$stage" PREFIX=/usr >/dev/null
test -x "$stage/usr/bin/bluetooth"
test -x "$stage/usr/bin/bluetooth-daemon"
page="$stage/usr/share/man/man1/bluetooth.1"
grep -q '^\.TH BLUETOOTH 1 ' "$page"
grep -q '^\.SH "NAME"' "$page"
page="$stage/usr/share/man/man8/bluetooth-daemon.8"
grep -q '^\.TH BLUETOOTH\\-DAEMON 8 ' "$page"
grep -q '^\.SH "NAME"' "$page"
make --no-print-directory uninstall DESTDIR="$stage" PREFIX=/usr >/dev/null
test -z "$(find "$stage" -type f)"
echo "install test passed"
