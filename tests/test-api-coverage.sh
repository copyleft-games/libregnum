#!/bin/bash
# Copyright 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# test-api-coverage.sh - every public function added in a release must be
# called by at least one test.
#
# Scans the public headers under src/ for gtk-doc blocks of functions that
# carry "Since: <version>" (or "Since: <version>.N", a micro release of
# it) and fails when a function name does not appear
# (as a whole word) in any tests/*.c or tests/*.h file.
#
# Usage: test-api-coverage.sh [-h|--help] [--license] [--since VERSION] [PROJECT_ROOT]
#   test-api-coverage.sh                  check 0.16 API in this checkout
#   test-api-coverage.sh --since 0.15     check the 0.15 API instead
#   test-api-coverage.sh --list ../other  print the functions found, no check
set -euo pipefail

show_help () {
    cat <<'EOF'
test-api-coverage.sh - every public function added in a release is called by a test

Usage: test-api-coverage.sh [options] [PROJECT_ROOT]

Options:
  --since VERSION   release whose functions to check, its micro releases
                    included (default: 0.16, so 0.16.4 too)
  --list            print the functions found and exit 0
  -h, --help        show this help
  --license         show the license

Examples:
  tests/test-api-coverage.sh
  tests/test-api-coverage.sh --since 0.15
  tests/test-api-coverage.sh --list .
EOF
}

show_license () {
    echo 'test-api-coverage.sh is free software: you can redistribute it and/or modify'
    echo 'it under the terms of the GNU Affero General Public License as published by'
    echo 'the Free Software Foundation, either version 3 of the License, or (at your'
    echo 'option) any later version. See <https://www.gnu.org/licenses/>.'
}

# functions_since <root> <version>: prints every documented function name
# whose gtk-doc block says "Since: <version>", one per line, sorted
functions_since () {
    if [[ $# -ne 2 ]]
    then
        echo 'functions_since() requires 2 positional arguments' >&2
        echo 'functions_since <root> <version>' >&2
        exit 2
    fi

    local root="${1}"
    local version="${2}"

    # the awk program is single-quoted on purpose: its $0 is awk's own
    # shellcheck disable=SC2016
    find "${root}/src" -name '*.h' ! -name '*-private.h' -print0 \
        | xargs -0 awk -v want="${version}" '
            # a gtk-doc block starts with "/**"; its first line names it
            /^\/\*\*[[:space:]]*$/ { in_block = 1; name = ""; first = 1; since = 0; next }
            in_block && first {
                first = 0
                if (match ($0, /^[[:space:]]*\*[[:space:]]+[a-z_][a-z0-9_]*:[[:space:]]*$/))
                {
                    name = $0
                    sub (/^[[:space:]]*\*[[:space:]]+/, "", name)
                    sub (/:[[:space:]]*$/, "", name)
                }
                next
            }
            in_block && /Since:/ {
                v = $0
                sub (/.*Since:[[:space:]]*/, "", v)
                sub (/[[:space:]]*$/, "", v)
                # a release covers its micro releases: 0.16 is 0.16 and 0.16.N
                if (v == want || index (v, want ".") == 1)
                    since = 1
            }
            in_block && /\*\// {
                if (name != "" && since)
                    print name
                in_block = 0
            }
        ' | sort -u
}

main () {
    local since='0.16'
    local list=0
    local root=''

    while [[ $# -gt 0 ]]
    do
        case "${1}" in
            -h|--help) show_help; exit 0 ;;
            --license) show_license; exit 0 ;;
            --since) since="${2:?--since needs a version}"; shift 2 ;;
            --list) list=1; shift ;;
            -*) echo "test-api-coverage: unknown option ${1}" >&2; exit 2 ;;
            *) root="${1}"; shift ;;
        esac
    done
    if [[ -z "${root}" ]]
    then
        root="$(CDPATH='' cd -- "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
    fi

    local functions
    functions="$(functions_since "${root}" "${since}")"
    if [[ "${list}" -eq 1 ]]
    then
        printf '%s\n' "${functions}"
        exit 0
    fi
    if [[ -z "${functions}" ]]
    then
        echo "test-api-coverage: no functions documented with Since: ${since}"
        exit 0
    fi

    # every identifier the test code mentions, once; a mention is a call
    # (or a function pointer handed somewhere, which also exercises it)
    local used
    # (C comments are stripped first: a function named only in a comment
    # is not tested)
    used="$(cat "${root}"/tests/*.c "${root}"/tests/*.h | perl -0777 -pe 's{/\*.*?\*/}{ }gs' \
        | grep -oE '[A-Za-z_][A-Za-z0-9_]*' | sort -u)"

    local missing=()
    local total
    local fn
    total="$(wc -l <<<"${functions}")"
    while IFS= read -r fn
    do
        [[ -n "${fn}" ]] && missing+=("${fn}")
    done < <(comm -23 <(printf '%s\n' "${functions}") <(printf '%s\n' "${used}"))

    if [[ ${#missing[@]} -gt 0 ]]
    then
        echo "test-api-coverage: ${#missing[@]} of ${total} functions new in ${since} are not called by any test:" >&2
        printf '  %s\n' "${missing[@]}" >&2
        exit 1
    fi
    echo "test-api-coverage: all ${total} functions new in ${since} are called by tests"
}

main "$@"
