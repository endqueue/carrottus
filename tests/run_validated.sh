#!/usr/bin/env bash
# Runs a Vulkan build's ctests under the Khronos validation layer, in two
# modes (validation, then synchronization validation), and fails on any
# message the layer writes.
#
#   tests/run_validated.sh <build directory> [--config <Config>] [--mode val|sync]...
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
# message in it is that one.
#
# The layer must come from the environment (VK_ADD_LAYER_PATH or an
# installed layer); this script sets no layer path. Logs go to
# <build directory>/run_validated/<mode>/<test>/, replaced on each run.
set -euo pipefail

usage() {
	echo "usage: $0 <build directory> [--config Debug|Release|RelWithDebInfo] [--mode val|sync]..." >&2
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
		case "$2" in val | sync) modes+=("$2") ;; *) usage ;; esac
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
	# The message id a test is meant to provoke, or nothing.
	local name="$1"
	[ -f "$expect_file" ] || return 0
	awk -v t="$name" '$0 !~ /^#/ && NF == 2 && $1 == t { print $2 }' "$expect_file"
}

failed=0
for mode in "${modes[@]}"; do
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
		want="$(expected_id "$t")"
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
