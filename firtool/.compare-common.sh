#!/usr/bin/env bash
# Shared one- and four-thread benchmark driver. Entry points select their builders and runners.
compare_backends() {
  local runs=${comparison_default_runs:-1} rebuild=0 threads backend key run timing log
  while (($#)); do
    case "$1" in
      -h|--help)
        printf '%s\n' "Usage: .compare.sh [--runs N] [--rebuild]" \
          "Compare Verilator and C++HDL native graph at one and four simulation threads." \
          "Reuse available simulator builds and call the build scripts for missing ones." \
          "--rebuild calls the build scripts for every configuration."
        return ;;
      --rebuild) rebuild=1 ;;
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
  for threads in 1 4; do
    for backend in verilator native-graph; do
      key="$backend.$threads"
      if ((rebuild)) || ! comparison_has_build "$backend" "$threads"; then
        printf 'Building %s with %s simulation thread(s). Log: %s\n' \
          "$backend" "$threads" "$results/$key.build.log"
        if ! comparison_build "$backend" "$threads" >"$results/$key.build.log" 2>&1; then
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
    for threads in 1 4; do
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

  python3 - "$results" "$runs" "$comparison_title" "$comparison_signature" "${comparison_check_cycles:-0}" <<'PY'
from math import isfinite
from pathlib import Path
from statistics import median
import re
import sys

results, runs, title, signature = Path(sys.argv[1]), int(sys.argv[2]), sys.argv[3], sys.argv[4]
check_cycles = sys.argv[5] == "1"
cycle_pattern = re.compile(r"XiangShan target cycles: (\d+)|cycleCnt = (\d+)|"
                           r"Native graph simulation finished after (\d+) cycles")
rows = {}
cycle_counts = {}
for threads in (1, 4):
    for backend in ("verilator", "native-graph"):
        key = f"{backend}.{threads}"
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
         f"{'Backend':<18} {'Threads':>7} {'Median seconds':>15} {'Verilator / backend':>20} {'1T / 4T':>10}  Result"]
for (backend, threads), (seconds, status) in rows.items():
    reference = rows["verilator", threads][0]
    single = rows[backend, 1][0]
    time = f"{seconds:.2f}" if seconds is not None else "-"
    ratio = f"{reference / seconds:.2f}x" if reference and seconds else "-"
    scaling = f"{single / seconds:.2f}x" if threads == 4 and single and seconds else "-"
    lines.append(f"{backend:<18} {threads:7} {time:>15} {ratio:>20} {scaling:>10}  {status}")
if check_cycles and len(passed_cycles) == 1:
    lines.append(f"Successful runs matched at {next(iter(passed_cycles)):,} simulated core cycles.")
lines.append(f"Logs and timings: {results}")
summary = "\n".join(lines)
(results / "summary.txt").write_text(summary + "\n")
print(summary)
raise SystemExit(any(status != "PASS" for _, status in rows.values()))
PY
}
