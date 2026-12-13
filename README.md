# qnx-schedscope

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
- Status: host tool built and tested on Linux; QNX cross-compile and on-target
  run still to be verified once SDP 8.0 access is available. This README will
  be updated with the exact toolchain/target used for that verification.

## License

MIT (see LICENSE).
