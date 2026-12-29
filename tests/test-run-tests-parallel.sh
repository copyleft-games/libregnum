#!/bin/bash
# test-run-tests-parallel.sh: build-aux/run-tests-parallel.sh under every job
# runner it supports: GNU parallel, moreutils parallel and xargs.
#
# Copyright (C) 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Every "parallel" program on PATH is classified by its --version output, so
# both implementations are tested when both are installed (they often are:
# moreutils ships one, GNU parallel another).  A runner that is not installed
# is reported as skipped.  Exit 0 when every runner tried passes.

set -uo pipefail

ROOT="$(readlink -f -- "$(dirname -- "${BASH_SOURCE[0]}")/..")"
RUNNER="${ROOT}/build-aux/run-tests-parallel.sh"
FAILS=0

fail () {
	printf 'not ok - %s\n' "${1}"
	FAILS=$(( FAILS + 1 ))
}

pass () {
	printf 'ok - %s\n' "${1}"
}

# make_fixture DIR: fake test binaries, one per behaviour
make_fixture () {
	local dir="${1}"

	mkdir -p -- "${dir}/bin dir"
	printf '#!/bin/bash\nprintf "ok 1 pass %%s\\n" "$*"\nexit 0\n' > "${dir}/bin dir/t-pass"
	printf '#!/bin/bash\nprintf "not ok 1 boom\\n"\nexit 3\n' > "${dir}/bin dir/t-fail"
	# shellcheck disable=SC2016 # expanded by the fixture, not here
	printf '#!/bin/bash\nsleep 1\nprintf "ok 1 slow %%s\\n" "${LRG_FIXTURE_ENV:-unset}"\n' > "${dir}/bin dir/t-slow1"
	printf '#!/bin/bash\nsleep 1\nprintf "ok 1 slow\\n"\n' > "${dir}/bin dir/t-slow2"
	printf '#!/bin/bash\nsleep 1\nprintf "ok 1 slow\\n"\n' > "${dir}/bin dir/t-slow3"
	chmod +x -- "${dir}/bin dir/"t-*
}

# check_runner IMPL PROG: the same checks against one job runner
check_runner () {
	local impl="${1}"
	local prog="${2}"
	local dir
	local out
	local rc
	local t0
	local secs

	dir="$(mktemp -d)"
	make_fixture "${dir}"

	# 1. all pass, a command prefix with arguments, logs where asked
	out="$(RUN_TESTS_PARALLEL_IMPL="${impl}" RUN_TESTS_PARALLEL_BIN="${prog}" \
		"${RUNNER}" -j 4 -o "${dir}/logs a" \
		"${dir}/bin dir/t-pass" "${dir}/bin dir/t-slow1" \
		-- env LRG_FIXTURE_ENV=set 2>&1)"
	rc=$?
	if [[ ${rc} -eq 0 ]] && grep -q '2 passed, 0 failed' <<< "${out}" \
		&& grep -q 'ok 1 pass --tap' "${dir}/logs a/t-pass.log" \
		&& grep -q 'ok 1 slow set' "${dir}/logs a/t-slow1.log"
	then
		pass "${impl}: passing binaries, command prefix, logs"
	else
		fail "${impl}: passing binaries (rc=${rc}): ${out}"
	fi

	# 1b. what each binary is told besides --tap
	RUN_TESTS_PARALLEL_IMPL="${impl}" RUN_TESTS_PARALLEL_BIN="${prog}" RUN_TESTS_PARALLEL_ARGS="-s /a/b -s /c" \
		"${RUNNER}" -j 2 -o "${dir}/logs d" "${dir}/bin dir/t-pass" > /dev/null 2>&1
	rc=$?
	if [[ ${rc} -eq 0 ]] && grep -q -- 'ok 1 pass --tap -s /a/b -s /c$' "${dir}/logs d/t-pass.log"
	then
		pass "${impl}: more words for each binary"
	else
		fail "${impl}: more words for each binary (rc=${rc}): $(cat "${dir}/logs d/t-pass.log")"
	fi

	# 2. a failure is reported by name with its log tail and exit 1
	out="$(RUN_TESTS_PARALLEL_IMPL="${impl}" RUN_TESTS_PARALLEL_BIN="${prog}" \
		"${RUNNER}" -j 2 -o "${dir}/logs b" \
		"${dir}/bin dir/t-pass" "${dir}/bin dir/t-fail" 2>&1)"
	rc=$?
	if [[ ${rc} -eq 1 ]] && grep -q 'FAILED: t-fail' <<< "${out}" \
		&& grep -q 'not ok 1 boom' <<< "${out}" \
		&& grep -q '1 passed, 1 failed' <<< "${out}" \
		&& [[ "$(cat "${dir}/logs b/t-fail.status")" == "3" ]]
	then
		pass "${impl}: failure reported with its log"
	else
		fail "${impl}: failure reporting (rc=${rc}): ${out}"
	fi

	# 3. jobs really overlap: three 1 s binaries at -j 3 take under 3 s
	t0="$(date +%s%N)"
	RUN_TESTS_PARALLEL_IMPL="${impl}" RUN_TESTS_PARALLEL_BIN="${prog}" \
		"${RUNNER}" -j 3 -o "${dir}/logs c" "${dir}/bin dir/t-slow1" \
		"${dir}/bin dir/t-slow2" "${dir}/bin dir/t-slow3" > /dev/null 2>&1
	rc=$?
	secs=$(( ($(date +%s%N) - t0) / 1000000 ))
	if [[ ${rc} -eq 0 && ${secs} -lt 2800 ]]
	then
		pass "${impl}: jobs run side by side (${secs} ms)"
	else
		fail "${impl}: jobs did not overlap (rc=${rc}, ${secs} ms)"
	fi

	rm -rf -- "${dir}"
}

# usage errors do not depend on the runner
"${RUNNER}" > /dev/null 2>&1
if [[ $? -eq 2 ]]
then
	pass "no binaries is a usage error"
else
	fail "no binaries is a usage error"
fi
"${RUNNER}" -j 0 x > /dev/null 2>&1
if [[ $? -eq 2 ]]
then
	pass "bad job count is a usage error"
else
	fail "bad job count is a usage error"
fi

# every parallel on PATH, by kind (first of each kind)
gnu_prog=""
more_prog=""
IFS=: read -r -a path_dirs <<< "${PATH}"
for d in "${path_dirs[@]}"
do
	p="${d}/parallel"
	[[ -x "${p}" && ! -d "${p}" ]] || continue
	if [[ "$("${p}" --version 2>/dev/null < /dev/null)" == *"GNU parallel"* ]]
	then
		[[ -n "${gnu_prog}" ]] || gnu_prog="${p}"
	else
		[[ -n "${more_prog}" ]] || more_prog="${p}"
	fi
done

if [[ -n "${gnu_prog}" ]]
then
	check_runner gnu "${gnu_prog}"
else
	printf 'ok - gnu # SKIP GNU parallel not installed\n'
fi
if [[ -n "${more_prog}" ]]
then
	check_runner moreutils "${more_prog}"
else
	printf 'ok - moreutils # SKIP moreutils parallel not installed\n'
fi
check_runner xargs xargs

# detection picks the right kind for each program
for pair in "gnu:${gnu_prog}" "moreutils:${more_prog}"
do
	kind="${pair%%:*}"
	prog="${pair#*:}"
	[[ -n "${prog}" ]] || continue
	out="$(RUN_TESTS_PARALLEL_BIN="${prog}" "${RUNNER}" -o "$(mktemp -d)" /bin/true 2>&1)"
	if grep -q "(${kind})" <<< "${out}"
	then
		pass "detects ${kind} from ${prog}"
	else
		fail "detects ${kind} from ${prog}: ${out}"
	fi
done

if [[ ${FAILS} -eq 0 ]]
then
	printf 'run-tests-parallel: all checks passed\n'
	exit 0
fi
printf 'run-tests-parallel: %d check(s) failed\n' "${FAILS}"
exit 1
