#!/bin/bash
# test-native-unchanged.sh - prove the native build commands did not change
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

# How it works
# ------------
# The native build (`make all`, `make -C tests all`, `make -C examples`) must
# print exactly the same commands before and after a build-system change.
# A stored golden file cannot express that portably (the commands embed
# pkg-config output, which differs between Fedora, Ubuntu and aarch64), so
# the baseline is produced on the spot:
#
#   1. hard-link copy the tree (cheap; nothing is written through the links)
#   2. in the copy, put every file that differs from BASE back to its BASE
#      content and delete files BASE does not have -- in the superproject
#      and in every initialised submodule, at the commit BASE records
#   3. run the same `make -Bn` commands in both trees and diff them, with
#      the copy's path rewritten to the real one
#
# `make -n` needs the dependency archives to exist (graylib's raylib rule
# is a shell test), so a native `make all` must have run first.
#
# Stored baseline
# ---------------
# --update-golden also writes the base's commands to tests/golden/
# native-make-n/commands.log.xz (its distinct lines, the tree's path replaced by @ROOT@) with a
# host.txt naming the machine that recorded them (architecture, OS
# release, compiler version, the base commit).  Every run then compares
# the current commands with that file as well, but only on a matching
# host: the commands embed pkg-config output and probe results, so on any
# other machine the stored file is reported as skipped and the live
# comparison above is the gate.  Files added since the recorded base are
# left out of both sides (as with --exclude-added), and version numbers
# are masked (a release changes them on purpose).

set -euo pipefail

usage () {
	cat <<'USAGE'
test-native-unchanged.sh - fail when the native build commands differ from
a base git ref.

Usage: test-native-unchanged.sh [-b REF] [-a] [-k] [ROOT]

Arguments:
  ROOT          libregnum checkout (default: the parent of this script)

Options:
  -b, --base REF  ref to compare against (default: merge-base with master)
  -a, --exclude-added
                  ignore files added since REF (a branch that adds sources):
                  their compiles and their entries in link lists; compares
                  the distinct command lines (order and counts not checked)
  -k, --keep      keep the scratch copy and the two command logs
  -u, --update-golden
                  record the base's commands in tests/golden/native-make-n/
                  (with this host's signature); review the diff, commit it
  -h, --help      show this help
  --license       show the license

Examples:
  tests/test-native-unchanged.sh
  tests/test-native-unchanged.sh --base v0.11.1
  tests/test-native-unchanged.sh --exclude-added
  make test-native-unchanged BASE=master
  make test-native-unchanged EXCLUDE_ADDED=1
  make update-native-golden BASE=master

Exit status: 0 when the commands match, 1 when they differ (a unified
diff is printed), 2 on usage or setup errors.
USAGE
}

license () {
	sed -n '2,16p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
}

die () {
	printf 'test-native-unchanged: %s\n' "$*" >&2
	exit 2
}

# restore_to_base <real_dir> <copy_dir> <commit>
#
# Make <copy_dir> look like <commit> for every path that differs between
# <commit> and the working tree of <real_dir>: tracked changes, staged
# changes and untracked (non-ignored) files.  Recurses into initialised
# submodules at the commit <commit> records for them.
restore_to_base () {
	if [[ $# -ne 3 ]]
	then
		die 'restore_to_base() requires 3 positional arguments'
	fi

	local real_dir="${1}"
	local copy_dir="${2}"
	local commit="${3}"
	local path
	local sub_path
	local sub_commit

	# changed or deleted tracked files, plus brand-new untracked ones
	while IFS= read -r -d '' path
	do
		# a submodule gitlink shows up as a changed path; handled below
		if [[ -d "${real_dir}/${path}" ]]
		then
			continue
		fi
		rm -f -- "${copy_dir}/${path}"
		if git -C "${real_dir}" cat-file -e "${commit}:${path}" 2>/dev/null
		then
			mkdir -p -- "$(dirname -- "${copy_dir}/${path}")"
			git -C "${real_dir}" show "${commit}:${path}" > "${copy_dir}/${path}"
			# keep the executable bit the base had
			if [[ "$(git -C "${real_dir}" ls-tree "${commit}" -- "${path}" | cut -c1-6)" == '100755' ]]
			then
				chmod +x -- "${copy_dir}/${path}"
			fi
		fi
	done < <(
		git -C "${real_dir}" diff -z --name-only --no-renames "${commit}" --
		git -C "${real_dir}" ls-files -z --others --exclude-standard
	)

	# submodules: compare each against the commit the base records for it
	while read -r sub_path
	do
		if [[ ! -e "${real_dir}/${sub_path}/.git" ]]
		then
			continue
		fi
		sub_commit="$(git -C "${real_dir}" ls-tree "${commit}" -- "${sub_path}" | awk '{print $3}')"
		if [[ -z "${sub_commit}" ]]
		then
			continue
		fi
		if ! git -C "${real_dir}/${sub_path}" cat-file -e "${sub_commit}^{commit}" 2>/dev/null
		then
			die "${sub_path}: base commit ${sub_commit} is not available locally"
		fi
		restore_to_base "${real_dir}/${sub_path}" "${copy_dir}/${sub_path}" "${sub_commit}"
	done < <(git -C "${real_dir}" config --file .gitmodules --get-regexp '\.path$' 2>/dev/null | awk '{print $2}')
}

# exclude_added_files <root> <base> <log>
#
# For a branch that adds sources: remove every mention of a .c/.h file
# added since <base> (the file, its object, dependency file, test binary
# and launcher program) from <log>, then reduce <log> to its sorted
# distinct lines.  What is left compares the build commands of everything both trees share; a
# changed flag or path still shows, the extra compile of a new file does
# not.  Line order and repeat counts are no longer compared.
exclude_added_files () {
	if [[ $# -ne 3 ]]
	then
		die 'exclude_added_files() requires 3 positional arguments'
	fi

	local root="${1}"
	local base="${2}"
	local log="${3}"
	local stem
	local program
	local sed_args=()

	while IFS= read -r stem
	do
		[[ -n "${stem}" ]] || continue
		stem="${stem%.*}"
		# a token naming the file in any build directory: src/x/y.c,
		# build/release/obj/src/x/y.o, tests/build/.../tests/test-y
		# a line about that file alone (its compile, its "CC" line) goes;
		# in a list (link line, archive loop) only its token goes
		sed_args+=(-e "\\#${stem}\\.[chod]\\b#{/^printf|[[:space:]]-c[[:space:]]/d}")
		sed_args+=(-e "s#[^ \"']*${stem}\.[chod]\b##g")
		# a test binary's link line is about that test alone
		sed_args+=(-e "\\#-o [^ ]*/tests/$(basename -- "${stem}")\\b#d")
		sed_args+=(-e "s#[^ \"']*/tests/$(basename -- "${stem}")\b##g")
		# an example's link line is about that example alone (examples/
		# compiles and links each program in one command, without -c)
		sed_args+=(-e "\\#-o [^ ]*/examples/$(basename -- "${stem}")\\b#d")
		# a new program of src/launcher/: its link line, its "LINK" line and
		# the sub-make that builds it.  The whole name, so that what is done
		# for lrgpack still shows when an lrgpack-gui is added
		if [[ "${stem}" == src/launcher/* ]]
		then
			program="${stem##*/}"
			sed_args+=(-e "\\#-o [^ ]*/${program}(\\.exe)?([[:space:]]|\$)#d")
			sed_args+=(-e "\\#^[[:space:]]*printf .*LINK.*[[:space:]]\"?${program}\"?[[:space:]]*\$#d")
			# (its last word is the program, by its name or its path)
			sed_args+=(-e "\\#^[[:space:]]*[^ ]*make +(--no-print-directory|-C +[^ ]+) +([^ ]+ +)*([^ ]*/)?${program}(\\.exe)?[[:space:]]*\$#d")
		fi
	done < <({
		git -C "${root}" diff --name-only --diff-filter=A "${base}" -- '*.c' '*.h'
		git -C "${root}" ls-files --others --exclude-standard -- '*.c' '*.h'
	} | sed -E 's#^(tests|examples)/##')

	# what make says of a file that is up to date is no command; a new
	# program that needs an archive has it said of that
	sed_args+=(-e "\\#^make(\\[[0-9]+\\])?: Nothing to be done for #d")

	# a source directory the base does not have (a new module): its
	# object directory's mkdir is part of adding it
	while IFS= read -r stem
	do
		[[ -n "${stem}" ]] || continue
		if ! git -C "${root}" cat-file -e "${base}:${stem}" 2>/dev/null
		then
			sed_args+=(-e "\\#^mkdir -p [^ ]*/obj/${stem}/?\$#d")
		fi
	done < <({
		git -C "${root}" diff --name-only --diff-filter=A "${base}" -- 'src/**.c' 'src/**.h'
		git -C "${root}" ls-files --others --exclude-standard -- 'src/**.c' 'src/**.h'
	} | xargs -r -n1 dirname | LC_ALL=C sort -u)

	if [[ ${#sed_args[@]} -gt 0 ]]
	then
		sed -E "${sed_args[@]}" "${log}" | sed -E 's/[ \t]+/ /g; s/ +$//' | LC_ALL=C sort -u > "${log}.x"
	else
		LC_ALL=C sort -u "${log}" > "${log}.x"
	fi
	mv -- "${log}.x" "${log}"
}

# The pkg-config packages config.mk and the dependencies probe (required
# and optional): their versions are part of the host signature
GOLDEN_PKGS=(
	glib-2.0 gobject-2.0 gio-2.0 gio-unix-2.0 gmodule-2.0 json-glib-1.0
	yaml-0.1 libsoup-3.0 libdex-1 sqlite3 openssl zlib libpq fribidi
	luajit python3-embed gjs-1.0 gobject-introspection-1.0 alsa openxr
	libavformat libavcodec libswscale libswresample x11 gl wayland-client
	xkbcommon readline
)

# host_signature <root> <commit>
#
# What the stored baseline depends on besides the sources: one key=value
# per line.  Two machines with the same signature print the same native
# commands for the same commit.
host_signature () {
	if [[ $# -ne 2 ]]
	then
		die 'host_signature() requires 2 positional arguments'
	fi

	local root="${1}"
	local commit="${2}"
	local os_id=''
	local os_version=''

	if [[ -r /etc/os-release ]]
	then
		os_id="$(sed -n 's/^ID=//p' /etc/os-release | tr -d '"')"
		os_version="$(sed -n 's/^VERSION_ID=//p' /etc/os-release | tr -d '"')"
	fi
	printf 'arch=%s\n' "$(uname -m)"
	printf 'os=%s-%s\n' "${os_id}" "${os_version}"
	printf 'cc=%s\n' "$("${CC:-gcc}" -dumpfullversion 2>/dev/null || echo unknown)"
	# the versions of every package the native build asks pkg-config about
	printf 'pkgs=%s\n' "$(for pkg in "${GOLDEN_PKGS[@]}"
	do
		printf '%s:%s ' "${pkg}" "$("${PKG_CONFIG:-pkg-config}" --modversion "${pkg}" 2>/dev/null || echo none)"
	done | sha256sum | cut -c1-16)"
	printf 'base=%s\n' "$(git -C "${root}" rev-parse "${commit}")"
}

# mask_versions <log>
#
# Replace version numbers in <log> (x.y.z anywhere, and the values of the
# @*VERSION*@ substitutions the .pc and header rules print) with @V@, then
# reduce it to sorted distinct lines again.
mask_versions () {
	if [[ $# -ne 1 ]]
	then
		die 'mask_versions() requires 1 positional argument'
	fi

	local log="${1}"

	sed -E -e 's/\b[0-9]+\.[0-9]+\.[0-9]+\b/@V@/g' \
		-e 's/(@[A-Z_]*VERSION[A-Z_]*@[|/])[0-9.]+/\1@V@/g' "${log}" | LC_ALL=C sort -u > "${log}.m"
	mv -- "${log}.m" "${log}"
}

# dry_run <tree> <log>
#
# Print the native build's commands for the root, tests and examples.
dry_run () {
	if [[ $# -ne 2 ]]
	then
		die 'dry_run() requires 2 positional arguments'
	fi

	local tree="${1}"
	local log="${2}"

	# a caller's MAKEFLAGS (-j, -n, variable overrides) must not leak in
	# TERM=dumb: rules.mk's colours come from tput and the terminal
	{
		export TERM=dumb
		echo '### make -Bn all'
		env -u MAKEFLAGS -u MFLAGS -u MAKELEVEL make -Bn --no-print-directory -C "${tree}" all 2>&1 || true
		echo '### make -Bn -C tests all'
		env -u MAKEFLAGS -u MFLAGS -u MAKELEVEL make -Bn --no-print-directory -C "${tree}/tests" all 2>&1 || true
		echo '### make -Bn -C examples'
		env -u MAKEFLAGS -u MFLAGS -u MAKELEVEL make -Bn --no-print-directory -C "${tree}/examples" 2>&1 || true
	} > "${log}"
}

main () {
	local root
	local base=''
	local keep=0
	local update_golden=0
	local golden_dir
	local golden_base
	local exclude_added=0
	local base_commit
	local scratch
	local copy
	local entry
	local rc=0

	root="$(CDPATH='' cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"

	while [[ $# -gt 0 ]]
	do
		case "${1}" in
			-b|--base)
				[[ $# -ge 2 ]] || die '--base needs a ref'
				base="${2}"
				shift 2
				;;
			-a|--exclude-added)
				exclude_added=1
				shift
				;;
			-k|--keep)
				keep=1
				shift
				;;
			-u|--update-golden)
				update_golden=1
				shift
				;;
			-h|--help)
				usage
				exit 0
				;;
			--license)
				license
				exit 0
				;;
			-*)
				usage >&2
				exit 2
				;;
			*)
				root="$(CDPATH='' cd -- "${1}" && pwd)"
				shift
				;;
		esac
	done

	if [[ -z "${base}" ]]
	then
		base="$(git -C "${root}" merge-base HEAD master)" || die 'no merge-base with master; pass --base'
	fi
	base_commit="$(git -C "${root}" rev-parse --verify "${base}^{commit}")" || die "unknown ref: ${base}"

	if [[ ! -f "${root}/deps/graylib/deps/raylib/src/libraylib.a" ]]
	then
		die 'no native dependency build found; run "make all" first'
	fi

	# the scratch copy lives under build/ (ignored, same filesystem for
	# hard links) and never includes itself
	scratch="${root}/build/.native-unchanged"
	rm -rf -- "${scratch}"
	copy="${scratch}/tree"
	mkdir -p -- "${copy}/build"

	# hard-link everything except build/ and trees/ (other worktrees)
	for entry in "${root}"/* "${root}"/.[!.]*
	do
		case "$(basename -- "${entry}")" in
			build|trees|.git)
				continue
				;;
		esac
		cp -al -- "${entry}" "${copy}/"
	done
	# the libregnum outputs the tests/examples rules expect to exist
	for entry in "${root}"/build/release "${root}"/build/debug
	do
		if [[ -d "${entry}" ]]
		then
			cp -al -- "${entry}" "${copy}/build/"
		fi
	done

	restore_to_base "${root}" "${copy}" "${base_commit}"

	dry_run "${copy}" "${scratch}/base.raw"
	dry_run "${root}" "${scratch}/current.log"
	# the base ran in the copy; rewrite its path to the real tree
	sed "s|${copy}|${root}|g" "${scratch}/base.raw" > "${scratch}/base.log"

	golden_dir="${root}/tests/golden/native-make-n"
	if [[ "${update_golden}" -eq 1 ]]
	then
		mkdir -p -- "${golden_dir}"
		# distinct lines only (what the comparison uses), xz-compressed:
		# ~3 MB of text becomes ~40 KB in the repository
		sed -E "s|${root}|@ROOT@|g; s/[ \t]+/ /g; s/ +\$//" "${scratch}/base.log" | LC_ALL=C sort -u \
			| xz -9 > "${golden_dir}/commands.log.xz"
		host_signature "${root}" "${base_commit}" > "${golden_dir}/host.txt"
		printf 'Recorded %s (%s distinct lines) from %s\n' "${golden_dir}/commands.log.xz" \
			"$(xz -dc -- "${golden_dir}/commands.log.xz" | wc -l)" "${base}"
	fi

	# the stored baseline, on the host that recorded it
	if [[ -f "${golden_dir}/commands.log.xz" && -f "${golden_dir}/host.txt" ]]
	then
		golden_base="$(sed -n 's/^base=//p' "${golden_dir}/host.txt")"
		if [[ "$(host_signature "${root}" "${golden_base}")" != "$(cat -- "${golden_dir}/host.txt")" ]]
		then
			printf 'SKIP: stored baseline recorded on another host (%s); the live comparison is the gate\n' \
				"$(paste -sd' ' "${golden_dir}/host.txt")"
		else
			xz -dc -- "${golden_dir}/commands.log.xz" | sed "s|@ROOT@|${root}|g" > "${scratch}/golden.log"
			cp -- "${scratch}/current.log" "${scratch}/current-golden.log"
			exclude_added_files "${root}" "${golden_base}" "${scratch}/golden.log"
			exclude_added_files "${root}" "${golden_base}" "${scratch}/current-golden.log"
			# a release changes every version string on purpose; mask them
			# so the stored file outlives the release that recorded it
			mask_versions "${scratch}/golden.log"
			mask_versions "${scratch}/current-golden.log"
			if ! diff -u --label 'stored baseline' --label 'current' "${scratch}/golden.log" "${scratch}/current-golden.log"
			then
				printf '\nFAIL: native build commands differ from the stored baseline (%s)\n' "${golden_dir}" >&2
				rc=1
			else
				printf 'Native build commands match the stored baseline (%s)\n' "${golden_base}"
			fi
		fi
	fi

	if [[ "${exclude_added}" -eq 1 ]]
	then
		exclude_added_files "${root}" "${base_commit}" "${scratch}/base.log"
		exclude_added_files "${root}" "${base_commit}" "${scratch}/current.log"
	fi

	if ! diff -u --label "base (${base})" --label 'current' "${scratch}/base.log" "${scratch}/current.log"
	then
		printf '\nFAIL: native build commands differ from %s\n' "${base}" >&2
		rc=1
	elif [[ "${rc}" -eq 0 ]]
	then
		printf 'Native build commands unchanged against %s (%s lines)\n' \
			"${base}" "$(wc -l < "${scratch}/current.log")"
	fi

	if [[ "${keep}" -eq 1 ]]
	then
		printf 'kept: %s\n' "${scratch}"
	else
		rm -rf -- "${scratch}"
	fi
	return "${rc}"
}

main "$@"
