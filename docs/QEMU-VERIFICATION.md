# QEMU verification (2026-12-13)

The generated QNX skeleton was run on QNX 8.0.0 itself, under QEMU
(x86_64, TCG emulation — the host VM has no `/dev/kvm`). Full guest
serial log: [qemu-run-2026-12-13.log](qemu-run-2026-12-13.log).

Result: all three `SCHED_FIFO` tasks (sensor_loop prio 30 / 10 ms,
control_loop prio 20 / 20 ms, telemetry prio 10 / 100 ms) ran 5 cycles
each at their analyzed priorities, interleaved in period order, and the
program exited 0 (`SCHEDSCOPE_DEMO_EXIT=0`). Guest `uname -a`:
`QNX noname 8.0.0 2026/10/30-09:10:05EDT x86pc x86_64`.

## How to reproduce

Prerequisites: QNX SDP 8.0 (QNX Everywhere non-commercial license) and
`qemu-system-x86_64` on the host.

```sh
# 1. Analyze + generate the skeleton (host)
./qnx-schedscope examples/robot-arm.csv --emit-qnx robot-arm-qnx.cpp

# 2. Cross-compile a finite, self-reporting demo build with the real SDP.
#    Without -DSCHEDSCOPE_DEMO_CYCLES the same file is the forever-running
#    skeleton (pause() in main, no per-cycle prints).
source ~/qnx800/qnxsdp-env.sh
qcc -Vgcc_ntox86_64 -std=c++17 -O2 -static \
    -DSCHEDSCOPE_DEMO_CYCLES=5 -o robot-arm-demo robot-arm-qnx.cpp

# 3. Build a QNX QEMU image with the demo on the data partition,
#    auto-run at startup.
mkdir -p qnx-qemu/local/snippets && cd qnx-qemu
cat > local/snippets/data_files.custom <<EOF
[uid=0 gid=0 perms=755] robot-arm-demo=$PWD/../robot-arm-demo
EOF
cat > local/snippets/post_start.custom <<'EOF'
echo SCHEDSCOPE_QEMU_BEGIN
uname -a
/data/robot-arm-demo
echo SCHEDSCOPE_DEMO_EXIT=$?
echo SCHEDSCOPE_QEMU_END
EOF
mkqnximage --type=qemu --arch=x86_64 --noprompt

# 4. Boot it (serial console to a log file; user networking, no bridge/KVM needed)
qemu-system-x86_64 -m 1024 -smp 2 --cpu max -nographic \
    -serial file:output/qemu.out -monitor none \
    -drive file=output/disk-qemu.vmdk,if=ide,id=drv0 \
    -kernel output/ifs.bin \
    -netdev user,id=net0 -device virtio-net-pci,netdev=net0 \
    -object rng-random,filename=/dev/urandom,id=rng0 \
    -device virtio-rng-pci,rng=rng0
grep -A20 SCHEDSCOPE_QEMU_BEGIN output/qemu.out
```

Notes:

- `-static` is only for image convenience; the default dynamic build
  (`interpreter /usr/lib/ldqnx-64.so.2`, needs `libc++.so.2`, `libm.so.3`,
  `libc.so.6`, `libgcc_s.so.1`) and the aarch64 build
  (`-Vgcc_ntoaarch64le_cxx`) also compile cleanly with qcc, but only the
  x86_64 static demo was booted in QEMU. No real-hardware run is claimed.
- `mkqnximage --run` expects a bridged network (`virbr0`/`br0`) and KVM;
  the manual QEMU command above avoids both, which is what was used for
  the recorded run on 2026-12-13.
- Timing in TCG emulation is not cycle-accurate: this verifies that the
  generated code creates the right `SCHED_FIFO` threads at the right
  priorities and periods on QNX 8.0, not worst-case timing on hardware.
