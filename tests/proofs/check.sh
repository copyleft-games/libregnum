#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-or-later
# Checks the proofs, if lake is there.  `make -C tests proofs` runs it; nothing else does.
cd "$(dirname "$0")" || exit 1
if ! command -v lake >/dev/null 2>&1; then
	echo "skipped: no lake"
	exit 0
fi
# Mathlib comes built.  It is never compiled here: that takes hours.
if [ ! -d .lake/packages/mathlib/.lake/build/lib ]; then
	lake exe cache get || exit 1
fi
if grep -rnE '\b(sorry|admit|native_decide)\b|^[[:space:]]*axiom ' LrgProofs --include='*.lean' | grep -v '^LrgProofs/Check.lean:'; then
	echo "proofs: that is no proof" >&2
	exit 1
fi
LEAN_NUM_THREADS="${LEAN_NUM_THREADS:-4}" lake build || exit 1
# the check is run again even when nothing changed, so that it always says what it saw
LEAN_NUM_THREADS="${LEAN_NUM_THREADS:-4}" lake env lean LrgProofs/Check.lean
