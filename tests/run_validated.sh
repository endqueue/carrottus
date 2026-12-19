#!/usr/bin/env bash
# Runs a Vulkan build's ctests under the Khronos validation layer, in two
# modes (validation, then synchronization validation), and fails on any
# message the layer writes. A D3D12 build's run under D3D12's debug layer
# instead, in a mode of its own (d3d12; card S108).
#
#   tests/run_validated.sh <build directory> [--config <Config>] [--mode val|sync|d3d12]...
#
# Runs from anywhere and builds nothing: the build directory is an already
# built multi-config tree (Debug by default; Carrottus GPU loads the layer
# only in a Debug build). Each test runs alone, with the layer writing to a
# file of its own (VK_LAYER_LOG_FILENAME) that is judged alone, never mixed
# with the test's output. A test that loaded the Vulkan loader must show
# the layer inserted (VK_LOADER_DEBUG=layer), and a run in which no test
# loaded it fails, so a missing layer never passes as silence.
#
# A message a test is meant to provoke (a refusal left to the layer) is
# named in tests/validated_expect.txt, one "<ctest name> <message id>" a
# line: that test then passes only if its log names the id, and every
# message in it is that one. A D3D12 id is written "D3D12-<number>"; each
# mode reads only its own API's ids. A third word names the one mode a
# message is provoked in ("<ctest name> <message id> sync": a hazard only
# synchronization validation sees, card S109); in every other mode that
# test must be silent, as an unlisted one.
#
# The d3d12 mode (written on Linux, not run yet: card X64): the Debug
# build's debug layer reports through crgpu_d3d12_debug_message, which
# prints "D3D12 <severity>: [ <id> ] ..." on the test's output; the mode
# keeps that output as the test's log and fails on any ERROR, CORRUPTION or
# WARNING line. Nothing shows the layer was on, so a provoked misuse proves
# it: a test listed with a Vulkan id and no D3D12 one fails in this mode
# until its D3D12 id is listed. GPU-based validation is turned on from
# outside the process (D3DConfig), never by the backend: run the mode with
# and without it.
#
# The layer must come from the environment (VK_ADD_LAYER_PATH or an
# installed layer); this script sets no layer path. Logs go to
# <build directory>/run_validated/<mode>/<test>/, replaced on each run.
set -euo pipefail

usage() {
	echo "usage: $0 <build directory> [--config Debug|Release|RelWithDebInfo] [--mode val|sync|d3d12]..." >&2
	exit 2
}

[ "$#" -ge 1 ] || usage
build_dir="$1"
shift
config="Debug"
modes=()
while [ "$#" -gt 0 ]; do
	case "$1" in
	--config)
		[ "$#" -ge 2 ] || usage
		case "$2" in Debug | Release | RelWithDebInfo) config="$2" ;; *) usage ;; esac
		shift 2
		;;
	--mode)
		[ "$#" -ge 2 ] || usage
		case "$2" in val | sync | d3d12) modes+=("$2") ;; *) usage ;; esac
		shift 2
		;;
	*) usage ;;
	esac
done
[ "${#modes[@]}" -gt 0 ] || modes=(val sync)

[ -d "$build_dir" ] || {
	echo "run_validated: no build directory $build_dir" >&2
	exit 2
}
build_dir="$(cd "$build_dir" && pwd)"
[ -f "$build_dir/CTestTestfile.cmake" ] || {
	echo "run_validated: $build_dir has no ctests (not a configured build)" >&2
	exit 2
}
script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
expect_file="$script_dir/validated_expect.txt"

# The tests, by name, as ctest lists them for this configuration.
mapfile -t tests < <(ctest --test-dir "$build_dir" -C "$config" -N | sed -n 's/^ *Test *#[0-9]*: \(.*\)$/\1/p')
[ "${#tests[@]}" -gt 0 ] || {
	echo "run_validated: ctest lists no tests in $build_dir" >&2
	exit 2
}

expected_id() {
	# The message id a test is meant to provoke in [mode]'s API, or nothing:
	# for d3d12 the number of each "D3D12-<number>" entry, one a line (a
	# test may provoke more than one, card S118), else a Vulkan one.
	local name="$1" mode="$2"
	[ -f "$expect_file" ] || return 0
	# A line with a third word counts in that mode alone.
	if [ "$mode" = d3d12 ]; then
		awk -v t="$name" -v m="$mode" '$0 !~ /^#/ && (NF == 2 || (NF == 3 && $3 == m)) && $1 == t && $2 ~ /^D3D12-[0-9]+$/ { sub(/^D3D12-/, "", $2); print $2 }' "$expect_file"
	else
		awk -v t="$name" -v m="$mode" '$0 !~ /^#/ && (NF == 2 || (NF == 3 && $3 == m)) && $1 == t && $2 !~ /^D3D12-/ { print $2 }' "$expect_file"
	fi
}

listed_at_all() {
	# Whether a test is listed with any id, of either API, for every mode (a
	# line naming one mode alone doesn't count elsewhere).
	local name="$1"
	[ -f "$expect_file" ] || return 1
	awk -v t="$name" '$0 !~ /^#/ && NF == 2 && $1 == t { found = 1 } END { exit found ? 0 : 1 }' "$expect_file"
}

run_d3d12() {
	# One test under D3D12's debug layer: its output is its log.
	local t="$1" run="$2"
	local start status took verdict want messages others
	start=$(date +%s)
	status=0
	ctest --test-dir "$build_dir" -C "$config" -R "^${t//./\\.}\$" -V --timeout 900 >"$run/ctest.txt" 2>&1 || status=$?
	took=$(($(date +%s) - start))
	verdict="pass"
	[ "$status" -ne 0 ] && verdict="FAIL (ctest exit $status)"
	grep -E '^([0-9]+: )?D3D12 (ERROR|CORRUPTION|WARNING): \[ [0-9]+ \]' "$run/ctest.txt" >"$run/layer.txt" || true
	messages=$(wc -l <"$run/layer.txt")
	want="$(expected_id "$t" d3d12)"
	if [ -z "$want" ]; then
		if listed_at_all "$t" && [ "$verdict" = pass ]; then
			verdict="FAIL (a provoked misuse with no D3D12 id listed; its messages are in $run/layer.txt)"
		elif [ "$messages" -ne 0 ] && [ "$verdict" = pass ]; then
			verdict="FAIL (the debug layer wrote $messages messages)"
		fi
	else
		# Each id listed must be in the output, and nothing else.
		local patterns="$run/expected.txt" id
		printf '[ %s ]\n' $want >"$patterns"
		others=$(grep -vcFf "$patterns" "$run/layer.txt" || true)
		if [ "$others" -ne 0 ] && [ "$verdict" = pass ]; then
			verdict="FAIL ($others messages besides the expected D3D12-$(echo $want | tr ' ' ','))"
		fi
		for id in $want; do
			if ! grep -qF "[ $id ]" "$run/layer.txt" && [ "$verdict" = pass ]; then
				verdict="FAIL (expected D3D12-$id, not in the test's output)"
			fi
		done
	fi
	printf '%-5s %-40s %4ss  %s\n' d3d12 "$t" "$took" "$verdict"
	[ "$verdict" = pass ]
}

failed=0
for mode in "${modes[@]}"; do
	if [ "$mode" = d3d12 ]; then
		for t in "${tests[@]}"; do
			if ! [[ "$t" =~ ^[A-Za-z0-9_.-]+$ ]]; then
				echo "run_validated: refusing test name '$t'" >&2
				failed=1
				continue
			fi
			run="$build_dir/run_validated/$mode/$t"
			mkdir -p "$run"
			rm -f "$run/layer.txt" "$run/ctest.txt"
			run_d3d12 "$t" "$run" || failed=1
		done
		continue
	fi
	env_mode=()
	[ "$mode" = sync ] && env_mode=(VK_LAYER_VALIDATE_SYNC=1)
	loaded_any=0
	for t in "${tests[@]}"; do
		# A ctest name is one ctest made; refuse anything a regex or a path
		# would read differently.
		if ! [[ "$t" =~ ^[A-Za-z0-9_.-]+$ ]]; then
			echo "run_validated: refusing test name '$t'" >&2
			failed=1
			continue
		fi
		run="$build_dir/run_validated/$mode/$t"
		mkdir -p "$run"
		rm -f "$run/layer.txt" "$run/ctest.txt"
		start=$(date +%s)
		status=0
		env VK_LOADER_DEBUG=layer VK_LAYER_LOG_FILENAME="$run/layer.txt" VK_LAYER_DEBUG_ACTION=VK_DBG_LAYER_ACTION_LOG_MSG \
			VK_LAYER_REPORT_FLAGS=error,warn,perf "${env_mode[@]}" \
			ctest --test-dir "$build_dir" -C "$config" -R "^${t//./\\.}\$" -V --timeout 900 >"$run/ctest.txt" 2>&1 || status=$?
		took=$(($(date +%s) - start))
		verdict="pass"
		if [ "$status" -ne 0 ]; then
			verdict="FAIL (ctest exit $status)"
		fi
		loader_seen=0
		if grep -q 'Insert instance layer\|Insert device layer\|LAYER:' "$run/ctest.txt"; then
			loader_seen=1
		fi
		if [ "$loader_seen" -eq 1 ]; then
			if grep -q 'Insert instance layer "VK_LAYER_KHRONOS_validation"' "$run/ctest.txt"; then
				loaded_any=1
			elif [ "$verdict" = pass ]; then
				verdict="FAIL (the loader ran without VK_LAYER_KHRONOS_validation)"
			fi
		fi
		want="$(expected_id "$t" "$mode")"
		messages=0
		if [ -s "$run/layer.txt" ]; then
			messages=$(grep -cE '^Validation (Error|Warning|Performance Warning|Information)' "$run/layer.txt" || true)
			if [ -z "$want" ]; then
				[ "$verdict" = pass ] && verdict="FAIL (the layer wrote $(wc -l <"$run/layer.txt") lines, $messages messages)"
			else
				others=$(grep -E '^Validation (Error|Warning|Performance Warning|Information)' "$run/layer.txt" | grep -vcF "$want" || true)
				if [ "$others" -ne 0 ] && [ "$verdict" = pass ]; then
					verdict="FAIL ($others messages besides the expected $want)"
				fi
			fi
		fi
		if [ -n "$want" ] && ! grep -qF "$want" "$run/layer.txt" 2>/dev/null && [ "$verdict" = pass ]; then
			verdict="FAIL (expected $want, not in the layer's log)"
		fi
		printf '%-5s %-40s %4ss  %s\n' "$mode" "$t" "$took" "$verdict"
		[ "$verdict" = pass ] || failed=1
	done
	if [ "$loaded_any" -eq 0 ]; then
		echo "run_validated: $mode: no test loaded VK_LAYER_KHRONOS_validation (VK_ADD_LAYER_PATH? a Debug build?)" >&2
		failed=1
	fi
done

if [ "$failed" -ne 0 ]; then
	echo "run_validated: FAILED (logs in $build_dir/run_validated/)"
	exit 1
fi
echo "run_validated: passed"
