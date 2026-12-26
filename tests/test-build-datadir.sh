#!/bin/bash
# test-build-datadir.sh - the install folder the library is compiled with
# Copyright (C) 2026  Zach Podbielniak
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU Affero General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU Affero General Public License for more details.
#
# You should have received a copy of the GNU Affero General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.

# LRG_DATADIR is where the library looks for installed materials and editor
# themes.  This checks what the build makes of PREFIX, DATADIR and DESTDIR,
# which objects get it, and that another PREFIX compiles those again and
# writes the .pc file again, and nothing else.  Nothing is compiled: the
# objects are empty files in a scratch build directory and make only says
# what it would do.  `make test-install' is the check with a real install.

set -euo pipefail

usage () {
	cat <<'USAGE'
test-build-datadir.sh - check the install folder the library is compiled with.

Usage: test-build-datadir.sh

Options:
  -h, --help  show this help
  --license   show the license

Examples:
  tests/test-build-datadir.sh
  make test-build-system
USAGE
}

case "${1:-}" in
	-h|--help)
		usage
		exit 0
		;;
	--license)
		sed -n '2,16p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
		exit 0
		;;
esac

BS_NAME='test-build-datadir'
# shellcheck source=tests/build-system-lib.sh
source "$(dirname -- "${BASH_SOURCE[0]}")/build-system-lib.sh"

SCRATCH="$(mktemp -d "${TMPDIR:-/tmp}/lrg-datadir-test.XXXXXX")"
trap 'rm -rf -- "${SCRATCH}"' EXIT

# A packager's environment must not decide what is checked here
unset PREFIX EXEC_PREFIX DATADIR LIBDIR INCLUDEDIR DESTDIR

# flag ARGS... -- LRG_DATADIR_CFLAGS as the shell gets it.  bs_var's printf
# stands in double quotes, which eat the flag's own: only the path is looked at.
flag () {
	bs_var LRG_DATADIR_CFLAGS "$@" | tr -d "\"'"
}

# ---- what it is ------------------------------------------------------------

bs_eq 'the default prefix' '-DLRG_DATADIR=/usr/local/share' "$(flag)"
bs_eq 'PREFIX' '-DLRG_DATADIR=/opt/lrg/share' "$(flag PREFIX=/opt/lrg)"
bs_eq 'DATADIR' '-DLRG_DATADIR=/srv/data' "$(flag PREFIX=/opt/lrg DATADIR=/srv/data)"
bs_eq 'DESTDIR is not in it' '-DLRG_DATADIR=/usr/share' \
	"$(flag PREFIX=/usr DESTDIR=/tmp/stage)"
bs_eq 'a relative PREFIX is made absolute' "-DLRG_DATADIR=${BS_ROOT}/out/share" \
	"$(flag PREFIX=out)"

# a cross build: a path of this machine only where it is one of the target's
if [[ "$(uname -m)" == 'x86_64' ]]
then
	bs_eq 'arm64 Linux has it' '-DLRG_DATADIR=/usr/share' "$(flag ARM64=1 PREFIX=/usr)"
fi
bs_eq 'Windows has none' '' "$(flag WINDOWS=1 PREFIX=/usr)"
bs_eq 'Android has none' '' "$(flag ANDROID=1 PREFIX=/usr)"

# ---- who gets it, and when it is compiled again ----------------------------

OBJ="${SCRATCH}/obj"
LIBRARY="${OBJ}/src/substance/lrg-substance-library.o"
SETTINGS="${OBJ}/src/editor/lrg-editor-settings.o"
OTHER="${OBJ}/src/core/lrg-engine.o"
PC="${SCRATCH}/libregnum-1.pc"

# in_scratch ARGS... -- make with the scratch build directory; the generated
# headers count as made, for a clean checkout has none
in_scratch () {
	bs_make -s -C "${BS_ROOT}" BUILDDIR="${SCRATCH}" PKG_CONFIG=: BUILD_GIR=0 \
		NO_BUILD_CONTAINER=1 -o src/lrg-version.h -o src/config.h "$@" 2>/dev/null
}

mkdir -p -- "$(dirname -- "${LIBRARY}")" "$(dirname -- "${SETTINGS}")" "$(dirname -- "${OTHER}")"

# what is asked for alone writes the flags' stamp too: it must not say the path
in_scratch PREFIX=/opt/one "${OBJ}/.cflags" "${OBJ}/.datadir" "${PC}" > /dev/null
out="$(in_scratch -n PREFIX=/opt/one "${LIBRARY}" "${SETTINGS}" "${OTHER}")"
bs_contains 'the materials get the flag' "-DLRG_DATADIR='\"/opt/one/share\"'" \
	"$(grep -e "-o ${LIBRARY}" <<< "${out}")"
bs_contains 'the editor themes get the same' "-DLRG_DATADIR='\"/opt/one/share\"'" \
	"$(grep -e "-o ${SETTINGS}" <<< "${out}")"
bs_not_contains 'others do not' 'LRG_DATADIR' "$(grep -e "-o ${OTHER}" <<< "${out}")"
bs_not_contains 'the stamp of all flags does not' 'LRG_DATADIR' "$(cat -- "${OBJ}/.cflags")"
bs_eq 'the .pc file has the prefix' 'prefix=/opt/one' "$(grep '^prefix=' "${PC}")"

touch -- "${LIBRARY}" "${SETTINGS}" "${OTHER}"
bs_eq 'the same PREFIX compiles nothing' '' \
	"$(in_scratch -n PREFIX=/opt/one "${LIBRARY}" "${SETTINGS}" "${OTHER}" "${PC}")"
bs_eq 'another DESTDIR compiles nothing' '' \
	"$(in_scratch -n PREFIX=/opt/one DESTDIR=/tmp/stage "${LIBRARY}" "${SETTINGS}" "${OTHER}" "${PC}")"

out="$(in_scratch -n PREFIX=/opt/two "${LIBRARY}" "${SETTINGS}" "${OTHER}" "${PC}")"
bs_contains 'another PREFIX compiles the materials' "-o ${LIBRARY}" "${out}"
bs_contains 'another PREFIX compiles the settings' "-o ${SETTINGS}" "${out}"
bs_contains 'another PREFIX writes the .pc file' '@PREFIX@|/opt/two|' "${out}"
bs_not_contains 'another PREFIX compiles nothing else' "-o ${OTHER}" "${out}"
bs_eq 'asking with -n changed nothing' '' \
	"$(in_scratch -n PREFIX=/opt/one "${LIBRARY}" "${SETTINGS}" "${OTHER}" "${PC}")"

in_scratch PREFIX=/opt/two "${PC}" > /dev/null
bs_eq 'the .pc file follows' 'prefix=/opt/two' "$(grep '^prefix=' "${PC}")"

bs_finish
