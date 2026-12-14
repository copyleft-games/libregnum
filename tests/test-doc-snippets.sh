#!/bin/bash
# Copyright 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# test-doc-snippets.sh - every C example in the given org pages compiles
# against the library's headers with warnings as errors.
#
# A `#+begin_src c` block is a whole translation unit when it has a `{`
# at column 0 (a function definition's body) or a top-level `#include`,
# `#define`, `typedef`, `struct` or `G_DECLARE_*` line; otherwise it is a
# list of statements and is wrapped in `static void snippet (void) { ... }`. Either way
# `#include <libregnum.h>` comes first. Blocks headed
# `#+begin_src c :snippet no` are skipped (pseudo-code, partial fragments).
# Blocks headed `#+begin_src c :snippet run` are whole programs: with
# --ldflags they are also linked and run (through --exec, the cross
# target's wrapper, when given), and must exit 0 within 300 s. The
# program is named .exe so Wine runs it too.
#
# Usage: test-doc-snippets.sh [-h|--help] [--license] [--cc CC] [--cflags FLAGS] [--ldflags FLAGS] FILE.org...
#   test-doc-snippets.sh --cc gcc --cflags "-I src ..." docs/modules/destruction/*.org
set -euo pipefail

# the temporary directory the EXIT trap removes
SNIPPET_WORK=''

show_help () {
    cat <<'EOF'
test-doc-snippets.sh - compile every C example of org documentation pages

Usage: test-doc-snippets.sh [options] FILE.org...

Options:
  --cc CC          compiler (default: $CC or gcc)
  --cflags FLAGS   compiler flags (include paths, defines)
  --ldflags FLAGS  link flags: also link and run `:snippet run` blocks
  --exec WRAPPER   run those programs through WRAPPER (qemu, wine on cross targets)
  --keep DIR       keep the generated sources in DIR
  -h, --help       show this help
  --license        show the license

Examples:
  tests/test-doc-snippets.sh --cflags "$(TEST_CFLAGS)" docs/modules/destruction/*.org
  tests/test-doc-snippets.sh --keep /tmp/snips docs/guides/destruction.org
EOF
}

show_license () {
    echo 'test-doc-snippets.sh is free software: you can redistribute it and/or modify'
    echo 'it under the terms of the GNU Affero General Public License as published by'
    echo 'the Free Software Foundation, either version 3 of the License, or (at your'
    echo 'option) any later version. See <https://www.gnu.org/licenses/>.'
}

# extract_blocks <file.org> <outdir>: writes every checked C block of the
# file as <outdir>/<n>.body (with its first line number in <n>.line)
extract_blocks () {
    if [[ $# -ne 2 ]]
    then
        echo 'extract_blocks() requires 2 positional arguments' >&2
        echo 'extract_blocks <file.org> <outdir>' >&2
        exit 2
    fi

    local org="${1}"
    local outdir="${2}"

    # the awk program is single-quoted on purpose: its $0 is awk's own
    # shellcheck disable=SC2016
    awk -v out="${outdir}" '
        tolower ($0) ~ /^[[:space:]]*#\+begin_src[[:space:]]+c([[:space:]]|$)/ {
            if ($0 ~ /:snippet[[:space:]]+no/)
            {
                skip = 1
                next
            }
            n++
            inside = 1
            file = out "/" n ".body"
            print NR + 1 > (out "/" n ".line")
            close (out "/" n ".line")
            if ($0 ~ /:snippet[[:space:]]+run/)
            {
                printf "" > (out "/" n ".run")
                close (out "/" n ".run")
            }
            printf "" > file
            next
        }
        tolower ($0) ~ /^[[:space:]]*#\+end_src/ {
            if (inside)
                close (file)
            inside = 0
            skip = 0
            next
        }
        inside { print >> file }
    ' "${org}"
}

# is_unit <body>: true when the block is a whole translation unit
is_unit () {
    grep -qE '^(\{|#include|#define|typedef |struct |G_DECLARE)' "${1}"
}

main () {
    local cc="${CC:-gcc}"
    local cflags=''
    local ldflags=''
    local wrapper=''
    local ran=0
    local keep=''
    local files=()

    while [[ $# -gt 0 ]]
    do
        case "${1}" in
            -h|--help) show_help; exit 0 ;;
            --license) show_license; exit 0 ;;
            --cc) cc="${2:?--cc needs a compiler}"; shift 2 ;;
            --cflags) cflags="${2?--cflags needs flags}"; shift 2 ;;
            --ldflags) ldflags="${2?--ldflags needs flags}"; shift 2 ;;
            --exec) wrapper="${2?--exec needs a command}"; shift 2 ;;
            --keep) keep="${2:?--keep needs a directory}"; shift 2 ;;
            -*) echo "test-doc-snippets: unknown option ${1}" >&2; exit 2 ;;
            *) files+=("${1}"); shift ;;
        esac
    done
    if [[ ${#files[@]} -eq 0 ]]
    then
        echo 'test-doc-snippets: no org files given' >&2
        exit 2
    fi

    local work
    if [[ -n "${keep}" ]]
    then
        mkdir -p "${keep}"
        work="${keep}"
    else
        work="$(mktemp -d)"
        # the trap runs after main returned: it needs a global, not the local
        SNIPPET_WORK="${work}"
        trap 'rm -rf -- "${SNIPPET_WORK}"' EXIT
    fi

    # the flags are a word list on purpose
    local -a flags
    read -r -a flags <<<"${cflags}"
    local -a lflags
    read -r -a lflags <<<"${ldflags}"
    local -a runner
    read -r -a runner <<<"${wrapper}"

    local total=0
    local failed=0
    local org
    for org in "${files[@]}"
    do
        local dir
        dir="${work}/$(basename "${org}" .org)"
        rm -rf -- "${dir}"
        mkdir -p "${dir}"
        extract_blocks "${org}" "${dir}"

        local body
        for body in "${dir}"/*.body
        do
            [[ -e "${body}" ]] || continue
            total=$((total + 1))
            local base="${body%.body}"
            local line
            line="$(cat "${base}.line")"
            {
                echo '#include <libregnum.h>'
                printf '#line %s "%s"\n' "${line}" "${org}"
                if is_unit "${body}"
                then
                    cat "${body}"
                else
                    echo 'static void snippet (void);'
                    echo 'static void snippet (void) {'
                    cat "${body}"
                    echo '}'
                fi
            } > "${base}.c"
            if ! "${cc}" -std=gnu89 -fsyntax-only -Wall -Wextra -Werror \
                    -Wno-unused-variable -Wno-unused-function -Wno-unused-parameter \
                    -Wno-unused-but-set-variable -Wno-declaration-after-statement \
                    "${flags[@]}" "${base}.c"
            then
                echo "test-doc-snippets: the block at ${org}:${line} does not compile" >&2
                failed=$((failed + 1))
            elif [[ -e "${base}.run" ]] && ! is_unit "${body}"
            then
                echo "test-doc-snippets: the block at ${org}:${line} is marked run but is not a whole program" >&2
                failed=$((failed + 1))
            elif [[ -e "${base}.run" && -n "${ldflags}" ]]
            then
                # a whole program: link it and run it
                ran=$((ran + 1))
                if ! "${cc}" -std=gnu89 -Wall -Wextra -Werror "${flags[@]}" \
                        "${base}.c" -o "${base}.exe" "${lflags[@]}"
                then
                    echo "test-doc-snippets: the program at ${org}:${line} does not link" >&2
                    failed=$((failed + 1))
                elif ! timeout 300 "${runner[@]}" "${base}.exe"
                then
                    echo "test-doc-snippets: the program at ${org}:${line} failed" >&2
                    failed=$((failed + 1))
                fi
            fi
        done
    done

    if [[ "${failed}" -gt 0 ]]
    then
        echo "test-doc-snippets: ${failed} of ${total} C blocks failed (did not compile, or a program did not link or run)" >&2
        exit 1
    fi
    echo "test-doc-snippets: all ${total} C blocks compile, ${ran} programs ran"
}

main "$@"
