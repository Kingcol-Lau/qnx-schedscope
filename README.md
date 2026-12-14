# qnx-schedscope

[![CI](https://github.com/Kingcol-Lau/qnx-schedscope/actions/workflows/ci.yml/badge.svg)](https://github.com/Kingcol-Lau/qnx-schedscope/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)
![QNX 8.0](https://img.shields.io/badge/QNX-8.0-00a99d)

**Know before you flash.** A host-side developer tool for QNX 8.0 real-time
task sets, built for the QNX Global Hackathon (Developer Tooling & Host
Tools category). Demo video: https://youtu.be/OJwNLBWjyAQ

Give it a CSV of periodic tasks (period, worst-case execution time,
deadline, fixed priority) and it:

1. Runs classic fixed-priority response-time analysis (Audsley et al.) and
   reports each task's worst-case response time and whether it meets its
   deadline, plus total CPU utilization.
2. Optionally emits a QNX 8.0-ready C++ skeleton: one `SCHED_FIFO` pthread
   per task at the analyzed priority, periodic via
   `clock_nanosleep(TIMER_ABSTIME)` on `CLOCK_MONOTONIC`, with the analysis
   verdict embedded as comments — so the code you flash cannot drift from
   the numbers you just verified.

## Quick start

```sh
cmake -B build && cmake --build build
# or: g++ -std=c++17 -O2 -o qnx-schedscope src/main.cpp

./build/qnx-schedscope examples/robot-arm.csv --emit-qnx robot-arm-qnx.cpp
./build/qnx-schedscope examples/overloaded.csv   # exits 2: deadline miss predicted
```

```text
$ ./build/qnx-schedscope examples/robot-arm.csv
task               prio     period       wcet   deadline   response  verdict
sensor_loop          30      10.00       2.00      10.00       2.00  OK
control_loop         20      20.00       4.00      20.00       6.00  OK
telemetry            10     100.00      10.00     100.00      18.00  OK
total utilization: 50.0%
verdict: SCHEDULABLE
```

### Exit codes (CI gate)

| Code | Meaning |
|---|---|
| 0 | Schedulable: every task meets its deadline |
| 2 | Deadline miss predicted for at least one task |
| 1 | Usage / parse error (message on stderr) |

That makes it a one-line CI gate for a task table checked into your repo:
`qnx-schedscope tasks.csv` fails the build the day a WCET or period change
breaks a deadline — before anything is flashed. This repo's own
[CI workflow](.github/workflows/ci.yml) does exactly that, and
`tests/run_tests.sh` (also wired into `ctest`) covers both examples plus
input-validation regressions.

## Input format

Header required; higher priority number = higher priority, matching the
QNX `SCHED_FIFO` convention:

```csv
name,period_ms,wcet_ms,deadline_ms,priority
sensor_loop,10,2,10,30
control_loop,20,4,20,20
telemetry,100,10,100,10
```

Rules enforced by the parser (violations exit 1 with the line number):
task names are unique C identifiers (`[A-Za-z_][A-Za-z0-9_]*`, they become
function names in the generated skeleton); period/WCET/deadline > 0 and
fully numeric (`10abc` is rejected, not truncated); priority in the QNX
SDP 8.x range 1–253 (above 63 needs privilege / `PROCMGR_AID_PRIORITY` by
default on target, and the tool says so). Fractional periods are fine:
the generated skeleton carries periods in nanoseconds, so 2.5 ms stays
2.5 ms.

## Generated QNX skeleton

The skeleton runs forever by default. Compile it with
`-DSCHEDSCOPE_DEMO_CYCLES=N` to get a finite, self-reporting demo build
(one line per task cycle, exits 0 after N cycles) — handy for QEMU smoke
tests and on-target CI:

```sh
source ~/qnx800/qnxsdp-env.sh
qcc -Vgcc_ntox86_64 -std=c++17 -O2 -static \
    -DSCHEDSCOPE_DEMO_CYCLES=5 -o robot-arm-demo robot-arm-qnx.cpp
```

A checked-in sample is at
[examples/robot-arm-qnx.cpp](examples/robot-arm-qnx.cpp); the test suite
fails if it ever drifts from what the generator emits.

## Analysis assumptions & limitations

Honest scope, so the verdict means what you think it means:

- Classic uniprocessor fixed-priority response-time analysis:
  `R_i = C_i + Σ ceil(R_i / T_j) · C_j` over higher-priority tasks,
  iterated to fixpoint. Exact for independent periodic tasks with
  deadlines ≤ periods under those assumptions.
- No blocking term (shared resources / priority inheritance), no release
  jitter, no self-suspension, no multiprocessor partitioning. Those are
  the roadmap, not hidden fine print.
- Distinct priorities recommended: equal-priority `SCHED_FIFO` tasks do
  not preempt each other, and the analysis adds no equal-priority blocking
  term (the tool warns when priorities collide).
- WCETs are inputs, not measurements: garbage WCET in, garbage verdict out.

## Verification status

| Check | Result |
|---|---|
| Host build + tests | g++/CMake, `-Wall -Wextra` clean; `tests/run_tests.sh` + `ctest` pass; GitHub Actions CI on every push |
| robot-arm example | Schedulable, 50% utilization, response times 2/6/18 ms |
| overloaded example | Deadline miss predicted (27 ms > 15 ms), exit code 2 |
| QNX SDP 8.0 cross-compile | `qcc -Vgcc_ntox86_64` (GCC 12.2.0) and aarch64 (`-Vgcc_ntoaarch64le_cxx`, e.g. Raspberry Pi 5) both compile the generated skeleton cleanly (2026-12-13) |
| Run on QNX 8.0 under QEMU | All three `SCHED_FIFO` tasks ran 5 cycles each at their analyzed priorities (30/20/10) and periods (10/20/100 ms), exit 0 (2026-12-13) |

Detail and reproduction steps:
[docs/QEMU-VERIFICATION.md](docs/QEMU-VERIFICATION.md) and the full guest
serial log [docs/qemu-run-2026-12-13.log](docs/qemu-run-2026-12-13.log).
Caveats, honestly: QEMU TCG timing is not cycle-accurate, and no
real-hardware (e.g. Raspberry Pi 5) run is claimed — the aarch64 build is
compile-verified only. One real fix came out of the SDP check: QNX
headers need `#define _QNX_SOURCE` before the includes for
`clock_nanosleep`/`CLOCK_MONOTONIC`/`pause` to be declared — the
generator emits it, so you don't have to rediscover it.

## Roadmap

Blocking terms and priority-inheritance analysis, jitter-aware response
times, and importing task sets from existing QNX trace/config formats.

## License

MIT (see LICENSE).
