#!/bin/bash
# run-tests-parallel.sh: run test binaries side by side, one log each.
#
# Copyright (C) 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Used by tests/Makefile's run-valgrind and run-sanitize: every binary runs
# as "CMD... BINARY --tap" with its output in LOGDIR/<name>.log and its exit
# status in LOGDIR/<name>.status; the summary is built from those files, never
# from the job runner's exit code.
#
# Job runners, in order (RUN_TESTS_PARALLEL_IMPL forces one):
#   gnu        GNU parallel:       parallel -q -j N SELF ::: BIN...
#   moreutils  moreutils parallel: parallel -j N SELF -- BIN...
#   xargs      xargs -0 -n 1 -P N SELF
# The two "parallel" programs share a name but not a syntax, so the script
# asks "parallel --version" which one it found.  Neither form passes any flag
# to SELF: moreutils' getopt would take a flag after the command as its own.
# A job learns its log directory from RUN_TESTS_PARALLEL_DIR instead.

set -uo pipefail

SELF="$(readlink -f -- "${BASH_SOURCE[0]}")"

usage () {
	cat <<'USAGE'
Usage: build-aux/run-tests-parallel.sh [OPTIONS] BINARY... -- CMD [ARG...]

Run each BINARY as "CMD ARG... BINARY --tap", up to N at a time, with its
output in LOGDIR/<binary>.log.  Without "-- CMD" the binaries run directly.
Prints PASS/FAIL per binary in the order given, the tail of every failed
log, and exits 1 if any failed.

Options:
  -j, --jobs N       jobs at once (default: nproc)
  -o, --logdir DIR   log directory (default: ./parallel-logs); emptied first
  -t, --tail N       lines of each failed log to print (default: 40)
  -h, --help         show this help
      --license      show the license

Environment:
  RUN_TESTS_PARALLEL_IMPL   gnu, moreutils or xargs (default: detect)
  RUN_TESTS_PARALLEL_BIN    the parallel program to use (default: parallel)

Examples:
  build-aux/run-tests-parallel.sh -j 8 -o logs build/debug/tests/test-a \
      build/debug/tests/test-b -- valgrind --error-exitcode=1
  RUN_TESTS_PARALLEL_IMPL=xargs build-aux/run-tests-parallel.sh t1 t2
  make -C tests run-valgrind VALGRIND_JOBS=4
USAGE
}

# job_main: one binary.  Called by the job runner with the binary as the only
# argument; the command and log directory come from RUN_TESTS_PARALLEL_DIR,
# what each binary is told besides --tap from RUN_TESTS_PARALLEL_ARGS.
job_main () {
	local dir="${RUN_TESTS_PARALLEL_DIR}"
	local bin="${1}"
	local name
	local cmd=()
	local status
	local more=()

	name="$(basename -- "${bin}")"
	if [[ -s "${dir}/.cmd" ]]
	then
		mapfile -d '' -t cmd < "${dir}/.cmd"
	fi
	# more words for each binary, as "-s /path/to/skip"
	read -r -a more <<< "${RUN_TESTS_PARALLEL_ARGS:-}"
	"${cmd[@]}" "${bin}" --tap "${more[@]}" > "${dir}/${name}.log" 2>&1 < /dev/null
	status=$?
	printf '%d\n' "${status}" > "${dir}/${name}.status"
	if [[ ${status} -eq 0 ]]
	then
		printf '  done  %s\n' "${name}"
	else
		printf '  FAIL  %s (exit %d)\n' "${name}" "${status}"
	fi
	# the job's own status is always 0: results are read from the files
	return 0
}

# detect_impl: which job runner to use
detect_impl () {
	local prog="${RUN_TESTS_PARALLEL_BIN:-parallel}"

	if [[ -n "${RUN_TESTS_PARALLEL_IMPL:-}" ]]
	then
		printf '%s\n' "${RUN_TESTS_PARALLEL_IMPL}"
		return 0
	fi
	if ! command -v "${prog}" > /dev/null 2>&1
	then
		printf 'xargs\n'
	elif [[ "$("${prog}" --version 2>/dev/null < /dev/null)" == *"GNU parallel"* ]]
	then
		printf 'gnu\n'
	else
		printf 'moreutils\n'
	fi
}

main () {
	local jobs=""
	local logdir="parallel-logs"
	local tail_lines=40
	local bins=()
	local cmd=()
	local impl
	local prog="${RUN_TESTS_PARALLEL_BIN:-parallel}"
	local bin
	local name
	local status
	local failed=()
	local passed=0
	local start
	local secs

	# job mode: re-invoked by the runner for one binary
	if [[ -n "${RUN_TESTS_PARALLEL_DIR:-}" ]]
	then
		job_main "$@"
		return $?
	fi

	# options, then binaries up to "--", then the command
	while [[ $# -gt 0 ]]
	do
		case "${1}" in
			-j|--jobs)    jobs="${2:?--jobs needs a value}"; shift 2 ;;
			-o|--logdir)  logdir="${2:?--logdir needs a value}"; shift 2 ;;
			-t|--tail)    tail_lines="${2:?--tail needs a value}"; shift 2 ;;
			-h|--help)    usage; return 0 ;;
			--license)    printf 'AGPL-3.0-or-later\n'; return 0 ;;
			--)           shift; cmd=("$@"); break ;;
			-*)           printf 'unknown option: %s\n' "${1}" >&2; usage >&2; return 2 ;;
			*)            bins+=("${1}"); shift ;;
		esac
	done
	if [[ ${#bins[@]} -eq 0 ]]
	then
		printf 'no binaries given\n' >&2
		return 2
	fi
	if [[ -z "${jobs}" ]]
	then
		jobs="$(nproc 2>/dev/null || printf '2')"
	fi
	if ! [[ "${jobs}" =~ ^[1-9][0-9]*$ ]]
	then
		printf 'bad job count: %s\n' "${jobs}" >&2
		return 2
	fi

	# a fresh log directory holding the command for the jobs
	mkdir -p -- "${logdir}" || return 2
	logdir="$(readlink -f -- "${logdir}")"
	find "${logdir}" -maxdepth 1 -type f \( -name '*.log' -o -name '*.status' -o -name '.cmd' \) -delete
	if [[ ${#cmd[@]} -gt 0 ]]
	then
		printf '%s\0' "${cmd[@]}" > "${logdir}/.cmd"
	else
		: > "${logdir}/.cmd"
	fi

	impl="$(detect_impl)"
	printf '==> %d binaries, %d at a time (%s), logs in %s\n' \
		"${#bins[@]}" "${jobs}" "${impl}" "${logdir}"
	start="$(date +%s)"

	# run; the runner's exit status means different things per runner
	case "${impl}" in
		gnu)
			RUN_TESTS_PARALLEL_DIR="${logdir}" \
				"${prog}" -q -j "${jobs}" "${SELF}" ::: "${bins[@]}" < /dev/null
			;;
		moreutils)
			RUN_TESTS_PARALLEL_DIR="${logdir}" \
				"${prog}" -j "${jobs}" "${SELF}" -- "${bins[@]}" < /dev/null
			;;
		xargs)
			printf '%s\0' "${bins[@]}" | RUN_TESTS_PARALLEL_DIR="${logdir}" \
				xargs -0 -n 1 -P "${jobs}" "${SELF}"
			;;
		*)
			printf 'unknown RUN_TESTS_PARALLEL_IMPL: %s\n' "${impl}" >&2
			return 2
			;;
	esac
	secs=$(( $(date +%s) - start ))

	# summary in the order given; a missing status file is a failure too
	printf '\n'
	for bin in "${bins[@]}"
	do
		name="$(basename -- "${bin}")"
		status="$(cat -- "${logdir}/${name}.status" 2>/dev/null || printf 'missing')"
		if [[ "${status}" == "0" ]]
		then
			passed=$(( passed + 1 ))
		else
			failed+=("${name}")
			printf '\n---- %s (exit %s): last %d lines of %s.log\n' \
				"${name}" "${status}" "${tail_lines}" "${name}"
			tail -n "${tail_lines}" -- "${logdir}/${name}.log" 2>/dev/null
		fi
	done
	printf '\n==> %d passed, %d failed in %ds\n' "${passed}" "${#failed[@]}" "${secs}"
	if [[ ${#failed[@]} -gt 0 ]]
	then
		printf 'FAILED: %s\n' "${failed[*]}"
		return 1
	fi
	return 0
}

main "$@"
