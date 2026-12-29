#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
BIN="${1:-$ROOT_DIR/bin/latex-calc}"
FIXTURES_DIR="$SCRIPT_DIR/fixtures"

if [ ! -x "$BIN" ]; then
	echo "error: binary not found or not executable: $BIN" >&2
	exit 1
fi

tmp_dir="$(mktemp -d)"
trap 'rm -rf "$tmp_dir"' EXIT

passed=0
failed=0
total=0

while IFS= read -r in_file; do
	total=$((total + 1))
	base="${in_file%.in}"
	name="$(basename "$base")"

	exp_out="${base}.out"
	exp_err="${base}.err"
	exp_exit_file="${base}.exit"
	args_file="${base}.args"

	if [ ! -f "$exp_out" ]; then
		echo "FAIL $name: missing expected stdout fixture $exp_out"
		failed=$((failed + 1))
		continue
	fi

	exp_exit=0
	if [ -f "$exp_exit_file" ]; then
		exp_exit="$(tr -d '[:space:]' < "$exp_exit_file")"
	fi

	args=()
	if [ -f "$args_file" ]; then
		read -ra args < "$args_file"
	fi

	act_out="$tmp_dir/${name}.out"
	act_err="$tmp_dir/${name}.err"

	set +e
	"$BIN" "${args[@]}" < "$in_file" > "$act_out" 2> "$act_err"
	act_exit=$?
	set -e

	ok=1

	if [ "$act_exit" -ne "$exp_exit" ]; then
		echo "FAIL $name: exit code expected $exp_exit, got $act_exit"
		ok=0
	fi

	if ! out_diff="$(diff -u "$exp_out" "$act_out")"; then
		echo "FAIL $name: stdout mismatch"
		printf '%s\n' "$out_diff"
		ok=0
	fi

	err_target="/dev/null"
	if [ -f "$exp_err" ]; then
		err_target="$exp_err"
	fi
	if ! err_diff="$(diff -u "$err_target" "$act_err")"; then
		echo "FAIL $name: stderr mismatch"
		printf '%s\n' "$err_diff"
		ok=0
	fi

	if [ "$ok" -eq 1 ]; then
		echo "PASS $name"
		passed=$((passed + 1))
	else
		failed=$((failed + 1))
	fi
done < <(LC_ALL=C find "$FIXTURES_DIR" -maxdepth 1 -name '*.in' | LC_ALL=C sort)

if [ "$total" -eq 0 ]; then
	echo "error: no fixtures found in $FIXTURES_DIR" >&2
	exit 1
fi

# Every "input => output" example printed by the help must be true.
for topic in equations functions notation; do
	total=$((total + 1))
	ok=1
	examples=0
	if ! help_text="$("$BIN" help "$topic")"; then
		echo "FAIL help_examples_$topic: help exited with an error"
		ok=0
	fi
	while IFS= read -r line; do
		[[ "$line" == *" => "* ]] || continue
		examples=$((examples + 1))
		input="${line%% => *}"
		expected="${line#* => }"
		actual="$(printf '%s\n' "$input" | "$BIN" 2>&1)" || true
		if [ "$actual" != "$expected" ]; then
			echo "FAIL help_examples_$topic: '$input' expected '$expected', got '$actual'"
			ok=0
		fi
	done <<< "$help_text"
	if [ "$examples" -eq 0 ]; then
		echo "FAIL help_examples_$topic: no examples found"
		ok=0
	fi
	if [ "$ok" -eq 1 ]; then
		echo "PASS help_examples_$topic"
		passed=$((passed + 1))
	else
		failed=$((failed + 1))
	fi
done

echo "$passed/$total passed, $failed failed"
[ "$failed" -eq 0 ]
