# qnx-schedscope

![qnx-schedscope — response-time analysis table and the real QNX 8.0.0 QEMU serial log](thumbnail.png)

A host-side developer tool for QNX 8.0 real-time task sets, prepared for the
QNX Global Hackathon (Developer Tooling & Host Tools category).

Give it a CSV of periodic tasks (period, worst-case execution time, deadline,
fixed priority) and it:

1. Runs classic fixed-priority response-time analysis (Audsley et al.) and
   reports each task's worst-case response time and whether it meets its
   deadline, plus total CPU utilization.
2. Optionally emits a QNX 8.0-ready C++ skeleton: one `SCHED_FIFO` pthread per
   task at the analyzed priority, periodic via `clock_nanosleep(TIMER_ABSTIME)`
   on `CLOCK_MONOTONIC`, with the analysis verdict embedded as comments.

## Build (host, Linux/macOS)

```sh
cmake -B build && cmake --build build
# or: g++ -std=c++17 -O2 -o qnx-schedscope src/main.cpp
```

## Run

```sh
./qnx-schedscope examples/robot-arm.csv --emit-qnx robot-arm-qnx.cpp
./qnx-schedscope examples/overloaded.csv   # exits 2: deadline miss predicted
```

The generated skeleton runs forever by default. Compile it with
`-DSCHEDSCOPE_DEMO_CYCLES=N` to get a finite, self-reporting demo build
(one line per task cycle, exits 0 after N cycles) — handy for QEMU smoke
tests and on-target CI:

```sh
qcc -Vgcc_ntox86_64 -std=c++17 -O2 -static \
    -DSCHEDSCOPE_DEMO_CYCLES=5 -o robot-arm-demo robot-arm-qnx.cpp
```

Input format (header required), higher priority number = higher priority,
matching QNX `SCHED_FIFO` convention:

```csv
name,period_ms,wcet_ms,deadline_ms,priority
sensor_loop,10,2,10,30
control_loop,20,4,20,20
telemetry,100,10,100,10
```

## QNX connection

- Targets QNX 8.0 (QNX Everywhere / SDP 8.0) task design: fixed-priority
  preemptive scheduling is QNX's core model, and the generated code uses
  QNX-supported POSIX APIs (`pthread_attr_setschedpolicy(SCHED_FIFO)`,
  `clock_nanosleep` with `TIMER_ABSTIME`).
- The generated skeleton is meant to be compiled with the QNX SDP 8.0
  toolchain (`qcc`) and run on QEMU or Raspberry Pi 5.
- Status (verified 2026-12-13): host tool built and tested on Linux
  (robot-arm schedulable at 50% utilization, response times 2/6/18 ms;
  overloaded correctly predicts a deadline miss, exit code 2).
- The generated skeleton was cross-compiled with the real QNX SDP 8.0
  toolchain (installed via QNX Everywhere non-commercial license):
  `qcc -Vgcc_ntox86_64 -std=c++17 -O2` (GCC 12.2.0) succeeds, producing
  `ELF 64-bit LSB pie executable, x86-64, dynamically linked, interpreter
  /usr/lib/ldqnx-64.so.2` (13,744 bytes). The aarch64 target
  (`-Vgcc_ntoaarch64le_cxx`, e.g. Raspberry Pi 5) also compiles cleanly.
  One real fix came out of this: QNX headers need `#define _QNX_SOURCE`
  before the includes for `clock_nanosleep`/`CLOCK_MONOTONIC`/`pause` to
  be declared — the generator now emits it.
- **Run on QNX 8.0 under QEMU (2026-12-13):** the generated robot-arm
  skeleton, built with `-DSCHEDSCOPE_DEMO_CYCLES=5`, was booted in a
  `mkqnximage --type=qemu` QNX 8.0.0 x86_64 image under
  `qemu-system-x86_64` (TCG emulation, no KVM on the host). All three
  `SCHED_FIFO` tasks ran 5 cycles each at their analyzed priorities
  (30/20/10) and periods (10/20/100 ms), interleaved in period order,
  and the program exited 0. Full guest serial log and reproduction
  steps: [docs/QEMU-VERIFICATION.md](docs/QEMU-VERIFICATION.md) and
  [docs/qemu-run-2026-12-13.log](docs/qemu-run-2026-12-13.log).
  Caveats, honestly: TCG timing is not cycle-accurate, and no
  real-hardware (e.g. Raspberry Pi 5) run is claimed — the aarch64
  build is compile-verified only.

## License

MIT (see LICENSE).
