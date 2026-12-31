#!/bin/bash
# test-install.sh - what is installed under a prefix is found there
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

# Installs into a scratch prefix and runs a program that lies neither there
# nor in this tree, with no variable that says where the files are: it must
# find the engine's materials, an editor theme and a head.  It must find none once
# the installed files are gone, or it had them from somewhere else.  Then the
# same prefix again with a DESTDIR, which must give the same library.
#
# The library in the build directory is linked again for the prefix, and once
# more for its own at the end.  That is why `make test' does not do this.

set -euo pipefail

usage () {
	cat <<'USAGE'
test-install.sh - check that an installed library finds its files.

Usage: test-install.sh [-c CC] [-f CFLAGS]

Options:
  -c, --cc CC          compiler (default: gcc)
  -f, --cflags CFLAGS  what a program that includes libregnum.h needs
  -h, --help           show this help
  --license            show the license

Environment:
  MAKE                 the make to install with (default: make)

Examples:
  make test-install
  make DEBUG=1 test-install
USAGE
}

CC='gcc'
CFLAGS=''
while [[ $# -gt 0 ]]
do
	case "${1}" in
		-c|--cc)
			CC="${2:?--cc needs a compiler}"
			shift 2
			;;
		-f|--cflags)
			CFLAGS="${2?--cflags needs flags}"
			shift 2
			;;
		-h|--help)
			usage
			exit 0
			;;
		--license)
			sed -n '2,16p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
			exit 0
			;;
		*)
			usage >&2
			exit 2
			;;
	esac
done

BS_NAME='test-install'
# shellcheck source=tests/build-system-lib.sh
source "$(dirname -- "${BASH_SOURCE[0]}")/build-system-lib.sh"
cd -- "${BS_ROOT}"

MAKE="${MAKE:-make}"
SCRATCH="$(mktemp -d "${TMPDIR:-/tmp}/lrg-install-test.XXXXXX")"
WHERE="${SCRATCH}/installed/prefix"
CHANGED=0

# Take the scratch files away, and give the build directory its own library back
finish () {
	local rc=$?

	rm -rf -- "${SCRATCH}"
	if [[ "${CHANGED}" -eq 1 ]]
	then
		"${MAKE}" --no-print-directory lib > /dev/null || rc=1
	fi
	exit "${rc}"
}
trap finish EXIT

# install_to ARGS... -- make install with the scratch prefix, and with the
# log only when it fails
install_to () {
	CHANGED=1
	if ! "${MAKE}" --no-print-directory install PREFIX="${WHERE}" "$@" > "${SCRATCH}/log" 2>&1
	then
		tail -n 40 -- "${SCRATCH}/log" >&2
		echo 'test-install: make install failed' >&2
		exit 1
	fi
}

install_to

mkdir -p -- "${SCRATCH}/a/b/c/d/e/f" "${SCRATCH}/empty"
cat > "${SCRATCH}/finds.c" <<'C'
#include <libregnum.h>

int
main (void)
{
	g_autofree gchar *theme = lrg_editor_settings_find_theme_file ("catppuccin-frappe");
	LrgSubstance     *oak = lrg_substance_library_get (lrg_substance_library_get_default (), "oak", NULL);

	g_autoptr(LrgHrtf) head = lrg_hrtf_new_named ("ku100", NULL);
	g_autoptr(LrgSpecies) deer = lrg_species_new_named ("deer", NULL);
	g_autoptr(LrgRoutine) baker = lrg_routine_new_named ("baker", NULL);
	g_autoptr(LrgFirearm) gun = lrg_firearm_find ("pistol-1911", NULL);
	g_autoptr(LrgCartridge) round = lrg_cartridge_find ("45-acp-jhp", NULL);

	g_print ("oak: %s\ntheme: %s\nhead: %s\ndeer: %s\nbaker: %s\ngun: %s\nround: %s\n", oak != NULL ? "found" : "none", theme != NULL ? theme : "none", head != NULL ? "found" : "none", deer != NULL ? "found" : "none", baker != NULL ? "found" : "none", gun != NULL ? "found" : "none", round != NULL ? "found" : "none");
	return 0;
}
C
PROGRAM="${SCRATCH}/a/b/c/d/e/f/finds"
# the flags are a list
# shellcheck disable=SC2086
"${CC}" ${CFLAGS} -o "${PROGRAM}" "${SCRATCH}/finds.c" \
	-L"${WHERE}/lib" -Wl,-rpath,"${WHERE}/lib" -llibregnum -lgobject-2.0 -lglib-2.0

# finds -- run the program with nothing that tells it where to look
finds () {
	(
		cd -- "${SCRATCH}/empty"
		env -u LRG_MATERIAL_PATH -u LRG_HRTF_PATH -u LRG_CREATURE_PATH -u LRG_ROUTINE_PATH -u LRG_FIREARM_PATH -u LRG_CARTRIDGE_PATH -u LRG_PROJECTILE_PATH -u LRG_EDITOR_THEME_PATH -u LD_LIBRARY_PATH \
			-u DISPLAY -u WAYLAND_DISPLAY HOME="${SCRATCH}/empty" \
			XDG_DATA_HOME="${SCRATCH}/empty" XDG_DATA_DIRS="${SCRATCH}/empty" \
			"${PROGRAM}" 2> /dev/null
	)
}

bs_eq 'an installed library finds its materials, themes, heads, creatures, routines, guns and cartridges' \
	"oak: found
theme: ${WHERE}/share/libregnum/editor/themes/catppuccin-frappe.yaml
head: found
deer: found
baker: found
gun: found
round: found" "$(finds)"
bs_eq 'the .pc file names the prefix' "prefix=${WHERE}" \
	"$(grep '^prefix=' "${WHERE}"/lib/pkgconfig/libregnum-*.pc)"
mv -- "${WHERE}/share" "${WHERE}/gone"
bs_eq 'and has them from nowhere else' 'oak: none
theme: none
head: none
deer: none
baker: none
gun: none
round: none' "$(finds)"

install_to DESTDIR="${SCRATCH}/stage"
bs_eq 'DESTDIR gives the same library' 'same' \
	"$(cmp -- "${WHERE}/lib/liblibregnum.so" "${SCRATCH}/stage${WHERE}/lib/liblibregnum.so" && echo same)"

bs_finish
