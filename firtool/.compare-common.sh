#!/usr/bin/env bash
# Shared benchmark driver. Entry points select their builders and runners.
compare_backends() {
  local runs=${comparison_default_runs:-1} rebuild=0 threads backend key run timing log
  local -a thread_counts=(1 4 8)
  while (($#)); do
    case "$1" in
      -h|--help)
        printf '%s\n' "Usage: .compare.sh [--runs N] [--rebuild] [--16_threads]" \
          "Compare Verilator and C++HDL native graph at 1, 4 and 8 simulation threads." \
          "--16_threads also builds and runs both simulators at 16 threads." \
          "Reuse available simulator builds and call the build scripts for missing ones." \
          "--rebuild times the build scripts for every configuration; skipped builds show cached." \
          "Run times are medians. Speedup is Verilator run time divided by native graph run time."
        return ;;
      --rebuild) rebuild=1 ;;
      --16_threads) thread_counts=(1 4 8 16) ;;
      --runs)
        (($# >= 2)) || { echo 'error: --runs requires a positive integer' >&2; return 2; }
        runs=$2
        shift
        ;;
      *) printf 'error: unknown argument %s\n' "$1" >&2; return 2 ;;
    esac
    shift
  done
  [[ $runs =~ ^[1-9][0-9]*$ ]] || { echo 'error: run count must be a positive integer' >&2; return 2; }
  mkdir -p "$comparison_root"
  local lock
  exec {lock}<>"$comparison_root/compare.lock"
  if ! flock -n "$lock"; then
    printf 'error: another benchmark holds %s\n' "$comparison_root/compare.lock" >&2
    exec {lock}>&-
    return 1
  fi
  local results
  results=$(mktemp -d "$comparison_root/compare.XXXXXX")
  printf 'Logs and timings: %s\n' "$results"
  comparison_setup

  local -A ready=()
  # Keep Bash's elapsed time separate from the builder's stdout and stderr.
  local TIMEFORMAT='%R'
  for threads in "${thread_counts[@]}"; do
    for backend in verilator native-graph; do
      key="$backend.$threads"
      if ((rebuild)) || ! comparison_has_build "$backend" "$threads"; then
        printf 'Building %s with %s simulation thread(s). Log: %s\n' \
          "$backend" "$threads" "$results/$key.build.log"
        if ! { time comparison_build "$backend" "$threads" >"$results/$key.build.log" 2>&1; } \
            2>"$results/$key.build.seconds"; then
          tail -n 20 "$results/$key.build.log" >&2
          echo 'BUILD FAILED' >"$results/$key.status"
          continue
        fi
      fi
      ready[$key]=1
    done
  done
  comparison_lock_builds
  for ((run = 1; run <= runs; ++run)); do
    for threads in "${thread_counts[@]}"; do
      for backend in verilator native-graph; do
        key="$backend.$threads"
        [[ ${ready[$key]+set} ]] || continue
        log="$results/$key.$run.log"
        timing="$results/$key.$run.seconds"
        printf 'Running %s with %s simulation thread(s), run %s/%s\n' "$backend" "$threads" "$run" "$runs"
        if ! comparison_run "$backend" "$threads" "$log" "$timing"; then
          echo 'RUN FAILED' >"$results/$key.status"
          unset 'ready[$key]'
        fi
      done
    done
  done

  python3 - "$results" "$runs" "$comparison_title" "$comparison_signature" \
    "${comparison_check_cycles:-0}" "${thread_counts[@]}" <<'PY'
from math import isfinite
from pathlib import Path
from statistics import median
import re
import sys

results, runs, title, signature = Path(sys.argv[1]), int(sys.argv[2]), sys.argv[3], sys.argv[4]
check_cycles = sys.argv[5] == "1"
thread_counts = [int(count) for count in sys.argv[6:]]
cycle_pattern = re.compile(r"XiangShan target cycles: (\d+)|cycleCnt = (\d+)|"
                           r"Native graph simulation finished after (\d+) cycles")
rows = {}
builds = {}
cycle_counts = {}
for threads in thread_counts:
    for backend in ("verilator", "native-graph"):
        key = f"{backend}.{threads}"
        timing = results / f"{key}.build.seconds"
        builds[backend, threads] = "cached"
        if timing.exists():
            # Bash's time keyword uses the current locale's decimal separator.
            elapsed = float(timing.read_text().strip().replace(",", "."))
            builds[backend, threads] = f"{elapsed:.2f}"
        status = results / f"{key}.status"
        if status.exists():
            rows[backend, threads] = (None, status.read_text().strip())
            continue
        try:
            times = []
            for run in range(1, runs + 1):
                log = (results / f"{key}.{run}.log").read_text()
                if signature not in log.splitlines():
                    raise ValueError("CHECKSUM FAILED")
                match = cycle_pattern.search(log)
                if match:
                    cycle_counts.setdefault((backend, threads), set()).add(int(match[match.lastindex]))
                elif check_cycles:
                    raise ValueError("MISSING CYCLES")
                seconds = float((results / f"{key}.{run}.seconds").read_text())
                if not isfinite(seconds) or seconds <= 0:
                    raise ValueError("INVALID TIME")
                times.append(seconds)
            rows[backend, threads] = (median(times), "PASS")
        except OSError:
            rows[backend, threads] = (None, "MISSING RESULT")
        except ValueError as error:
            rows[backend, threads] = (None, str(error))

if check_cycles:
    passed_cycles = {n for key, (elapsed, _) in rows.items() if elapsed is not None
                     for n in cycle_counts.get(key, ())}
    if len(passed_cycles) > 1:
        rows = {key: (None, "CYCLE MISMATCH") if elapsed is not None else (elapsed, status)
                for key, (elapsed, status) in rows.items()}

lines = [f"{title}, -O2, {runs} run(s) per configuration",
         "Run times are medians. Speedup = Verilator run time / native graph run time.",
         "Threads  Verilator compile s  Native graph compile s  Verilator run s  Native graph run s  Speedup  Result"]
for threads in thread_counts:
    verilator, v_status = rows["verilator", threads]
    native, n_status = rows["native-graph", threads]
    v_run = f"{verilator:.2f}" if verilator else "-"
    n_run = f"{native:.2f}" if native else "-"
    speedup = f"{verilator / native:.2f}x" if verilator and native else "-"
    result = "; ".join(f"{backend}: {status}" for backend, status in
                       (("Verilator", v_status), ("Native graph", n_status)) if status != "PASS") or "PASS"
    lines.append(f"{threads:7}  {builds['verilator', threads]:>19}  {builds['native-graph', threads]:>22}  "
                 f"{v_run:>15}  {n_run:>18}  {speedup:>7}  {result}")
if check_cycles and len(passed_cycles) == 1:
    lines.append(f"Successful runs matched at {next(iter(passed_cycles)):,} simulated core cycles.")
lines.append(f"Logs and timings: {results}")
summary = "\n".join(lines)
(results / "summary.txt").write_text(summary + "\n")
print(summary)
raise SystemExit(any(status != "PASS" for _, status in rows.values()))
PY
}
