"""Trace the first sys_putc in the Lab 5 exit program with two GDBs."""

import os
import re
import signal
import subprocess
import time
from pathlib import Path

output = Path("obj/lab5-trace").resolve()
output.mkdir(exist_ok=True)
qemu = os.environ.get(
    "QEMU_DEBUG_BIN",
    str(Path.home() / "src/qemu-4.1.1/riscv64-softmmu/qemu-system-riscv64"),
)
port = int(os.environ.get("LAB5_GDB_PORT", "1245"))
objdump = "riscv64-unknown-elf-objdump"


def disassemble(path):
    return subprocess.check_output([objdump, "-d", path], text=True)


def symbol_address(disassembly, name):
    pattern = rf"(?m)^([0-9a-f]+) <{re.escape(name)}>:$"
    return int(re.search(pattern, disassembly)[1], 16)


def instruction_address(disassembly, symbol, instruction):
    function = disassembly.split(f"<{symbol}>:", 1)[1].split("\n\n", 1)[0]
    pattern = rf"(?m)^\s*([0-9a-f]+):\s+[0-9a-f]+\s+{instruction}[ \t]*$"
    return int(re.search(pattern, function)[1], 16)


# 从本轮构建的反汇编定位 sys_putc 的 ecall、内核 syscall 和真正的 sret。
# 用户 PC 与 EPC+4 用来关联同一次调用的两份日志。注释会改变源码行号；
# 使用指令地址和符号推导能避免对旧截图或旧编译器地址的依赖。
user = disassemble("obj/__user_exit.out")
kernel = disassemble("bin/kernel")
ecall = instruction_address(user, "sys_putc", "ecall")
resume = ecall + 4
handler = symbol_address(kernel, "syscall")
sret = instruction_address(kernel, "__trapret", "sret")

# 宿主侧断点针对 QEMU 原生进程。TCG 翻译 ecall 后会调用 raise helper，
# 异常交付处可看 medeleg 和 stvec；TCG 的 sret helper 从 sepc 取得返回目标，
# 并由 SPP 选择返回模式。对 PC 加条件是为了跟踪同一个字符输出调用，
# 各断点记录短调用栈后自动继续，另一份 GDB 才能推动虚拟 CPU。
host_commands = rf"""
set pagination off
set confirm off
break helper_raise_exception if exception == 8 && env->pc == {ecall:#x}
commands
silent
printf "TCG helper: pc=%#lx priv=%lu exception=%u\n", env->pc, env->priv, exception
bt 3
disable 1
continue
end
break riscv_cpu_do_interrupt
commands
silent
set $cpu = (RISCVCPU *)((char *)cs)
if cs->exception_index == 8 && $cpu->env.pc == {ecall:#x}
    printf "Deliver ecall: pc=%#lx priv=%lu exception=%d medeleg=%#lx stvec=%#lx\n", $cpu->env.pc, $cpu->env.priv, cs->exception_index, $cpu->env.medeleg, $cpu->env.stvec
    bt 3
    disable 2
end
continue
end
break helper_sret if env->sepc == {resume:#x}
commands
silent
printf "TCG sret helper: priv=%lu sepc=%#lx mstatus=%#lx\n", env->priv, env->sepc, env->mstatus
bt 3
disable 3
continue
end
run
"""
# 客体侧通过 remote stub 调试 RV64。加载 kernel 和独立用户 ELF 后，按
# 用户 ecall、__alltraps、内核分发器、sret 及用户恢复地址顺序布置硬件断点。
# 对照 sp/sscratch 和 trapframe，能解释软件如何换栈；对照硬件 sepc 与保存帧 EPC，
# 能解释为何分发时两者短暂不同以及最后如何写回。
guest_commands = rf"""
set pagination off
set confirm off
file bin/kernel
target remote :{port}
add-symbol-file obj/__user_exit.out
hbreak *{ecall:#x}
continue
printf "Before ecall: pc=%#lx a0=%lu a1=%lu sp=%#lx\n", $pc, $a0, $a1, $sp
x/i $pc
delete
hbreak __alltraps if $scause == 8 && $sepc == {ecall:#x}
continue
printf "Trap entry: pc=%#lx scause=%lu sepc=%#lx sstatus=%#lx\n", $pc, $scause, $sepc, $sstatus
printf "Stack swap pending: sp=%#lx sscratch=%#lx\n", $sp, $sscratch
delete
hbreak *{handler:#x} if $scause == 8 && $sepc == {ecall:#x}
continue
printf "Dispatcher: nr=%lu arg1=%lu tf.epc=%#lx\n", current->tf->gpr.a0, current->tf->gpr.a1, current->tf->epc
printf "Stacks after SAVE_ALL: sp=%#lx tf.sp=%#lx sscratch=%#lx\n", $sp, current->tf->gpr.sp, $sscratch
delete
hbreak *{sret:#x} if $sepc == {resume:#x}
continue
printf "Before sret: pc=%#lx sepc=%#lx sstatus=%#lx a0=%lu\n", $pc, $sepc, $sstatus, $a0
x/i $pc
delete
hbreak *{resume:#x}
continue
printf "After sret: pc=%#lx a0=%lu sp=%#lx\n", $pc, $a0, $sp
x/i $pc
detach
"""
(output / "host.gdb").write_text(host_commands)
(output / "guest.gdb").write_text(guest_commands)

with (output / "host.log").open("w") as host_log:
    host = subprocess.Popen(
        ["gdb", "-nx", "-batch", "-x", str(output / "host.gdb"), "--args", qemu,
         "-machine", "virt", "-display", "none", "-monitor", "none", "-serial",
         f"file:{output / 'serial.log'}", "-bios", "default", "-device",
         "loader,file=bin/ucore.img,addr=0x80200000", "-gdb", f"tcp:127.0.0.1:{port}", "-S"],
        stdout=host_log, stderr=subprocess.STDOUT, start_new_session=True,
    )
    try:
        # Read the socket table without opening a connection to the GDB stub.
        for _ in range(100):
            if host.poll() is not None:
                raise RuntimeError("QEMU failed to launch under GDB; see host.log")
            sockets = Path("/proc/net/tcp").read_text().splitlines()[1:]
            if any(line.split()[1:4:2] == [f"0100007F:{port:04X}", "0A"] for line in sockets):
                break
            time.sleep(0.1)
        else:
            raise RuntimeError("QEMU GDB stub did not start; see host.log")
        guest = subprocess.run(
            ["gdb-multiarch", "-nx", "-batch", "-x", str(output / "guest.gdb")],
            timeout=20, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
        )
        (output / "guest.log").write_text(guest.stdout)
        guest.check_returncode()
    finally:
        if host.poll() is None:
            os.killpg(host.pid, signal.SIGTERM)
        host.wait(timeout=5)

expected = ["TCG helper:", "Deliver ecall:", "TCG sret helper:"]
host_log = (output / "host.log").read_text()
if any(record not in host_log for record in expected):
    raise RuntimeError("A QEMU breakpoint did not report the selected ecall; see host.log")
print(f"Matched host and guest trace in {output}")
