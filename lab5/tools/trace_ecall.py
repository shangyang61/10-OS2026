import os
import re
import signal
import subprocess as sp
import time
from pathlib import Path

directory = Path.cwd()
output = directory / "obj/lab5-trace"
output.mkdir(exist_ok=True)
qemu = os.environ.get("QEMU_DEBUG_BIN", str(Path.home() / "src/qemu-4.1.1/riscv64-softmmu/qemu-system-riscv64"))
objdump = "riscv64-unknown-elf-objdump"
port = 1245

user = sp.check_output([objdump, "-d", "obj/__user_exit.out"], text=True)
kernel = sp.check_output([objdump, "-d", "bin/kernel"], text=True)
ecalls = re.findall(r"(?m)^\s*([0-9a-f]+):\s+[a-f0-9]+\s+ecall\s*$", user)
trap_return = kernel.split("<__trapret>:", 1)[1]
sret = re.search(r"(?m)^\s*([0-9a-f]+):\s+[a-f0-9]+\s+sret\s*$", trap_return)[1]
assert ecalls

host_commands = r"""
set pagination off
set confirm off
break helper_raise_exception if exception == 8
commands
silent
printf "QEMU ecall helper: exception=%u\n", exception
bt 3
continue
end
break riscv_cpu_do_interrupt
commands
silent
if cs->exception_index == 8
    printf "QEMU delivers ecall: exception_index=%d\n", cs->exception_index
    bt 3
end
continue
end
break helper_sret if env->sepc >= 0x800020 && env->sepc < 0x810000
commands
silent
printf "QEMU sret helper: priv=%lu sepc=%#lx mstatus=%#lx\n", env->priv, env->sepc, env->mstatus
bt 3
continue
end
run
"""
breakpoints = chr(10).join("hbreak *0x" + addr for addr in ecalls)
guest_commands = rf"""
set pagination off
set confirm off
file bin/kernel
target remote :{port}
add-symbol-file obj/__user_exit.out
{breakpoints}
continue
set $user_pc = $pc
printf "Before ecall: pc=%#lx a0=%lu a1=%lu\n", $pc, $a0, $a1
x/i $pc
delete
hbreak __alltraps
"""
# Delete resets the existing breakpoints but GDB's numbering keeps increasing.
guest_commands = guest_commands + rf"""
condition {len(ecalls)+1} ($scause == 8 && $sepc == $user_pc)
continue
printf "Trap entry: pc=%#lx scause=%lu sepc=%#lx sstatus=%#lx\n", $pc, $scause, $sepc, $sstatus
delete
hbreak *0x{sret}
condition {len(ecalls)+2} ($sepc == $user_pc + 4)
continue
printf "Before sret: pc=%#lx sepc=%#lx sstatus=%#lx a0=%lu\n", $pc, $sepc, $sstatus, $a0
x/i $pc
delete
hbreak *($user_pc + 4)
continue
printf "After sret: pc=%#lx a0=%lu\n", $pc, $a0
x/i $pc
detach
"""
(output / "host.gdb").write_text(host_commands)
(output / "guest.gdb").write_text(guest_commands)

with (output / "host.log").open("w") as host_log:
    host = sp.Popen(["gdb", "-nx", "-batch", "-x", str(output / "host.gdb"),
                     "--args", str(qemu), "-machine", "virt", "-display", "none",
                     "-monitor", "none", "-serial", f"file:{output / 'serial.log'}",
                     "-bios", "default", "-device", "loader,file=bin/ucore.img,addr=0x80200000",
                     "-gdb", f"tcp:127.0.0.1:{port}", "-S"],
                    stdout=host_log, stderr=sp.STDOUT, start_new_session=True)
    try:
        # Detect the listening socket without consuming the GDB remote connection.
        for _ in range(100):
            tcp = Path("/proc/net/tcp").read_text()
            if f"0100007F:{port:04X}" in tcp:
                break
            if host.poll() is not None:
                raise RuntimeError("QEMU failed to launch under GDB")
            time.sleep(0.1)
        else:
            raise RuntimeError("QEMU GDB stub did not start")
        result = sp.run(["gdb-multiarch", "-nx", "-batch", "-x", str(output / "guest.gdb")],
                        timeout=20, text=True, stdout=sp.PIPE, stderr=sp.STDOUT)
        (output / "guest.log").write_text(result.stdout)
        result.check_returncode()
    finally:
        os.killpg(host.pid, signal.SIGTERM) if host.poll() is None else None
        host.wait(timeout=5)
