#include <riscv.h>

    .altmacro
    .align 2
    /*
     * 【框架：RISC-V 硬件 trap 与软件现场】硬件写入异常 CSR、切换特权级后跳到 stvec，
     * 不会自动切换 sp 或保存通用寄存器。这里用 sscratch 在 U→S 时取得可信的内核栈顶，
     * S→S 的嵌套异常则继续当前内核栈。36 个 XLEN 槽对应 trap.h 的 32 个 GPR
     * 以及 status、epc、tval、cause。在 RV64 下共 288 字节，仍保持 16 字节对齐。
     */
    .macro SAVE_ALL
    LOCAL _restore_kernel_sp
    LOCAL _save_context

    # If coming from userspace, preserve the user stack pointer and load
    # the kernel stack pointer. If we came from the kernel, sscratch
    # will contain 0, and we should continue on the current stack.
    /*
     * 交换前若在 U 态，sp 是用户值，sscratch 指向当前进程内核栈顶；交换后 sp 可供内核
     * 安全压栈，旧用户 sp 暂存在 sscratch。若原 sscratch=0，sp 暂变成零，从 sscratch
     * 立即恢复旧内核 sp 后再写内存。两种来源最终都把触发时的原 sp 记录到帧的第 2 槽。
     */
    csrrw sp, sscratch, sp
    bnez sp, _save_context

_restore_kernel_sp:
    csrr sp, sscratch
_save_context:
    addi sp, sp, -36 * REGBYTES
    # save x registers
    STORE x0, 0*REGBYTES(sp)
    STORE x1, 1*REGBYTES(sp)
    STORE x3, 3*REGBYTES(sp)
    STORE x4, 4*REGBYTES(sp)
    STORE x5, 5*REGBYTES(sp)
    STORE x6, 6*REGBYTES(sp)
    STORE x7, 7*REGBYTES(sp)
    STORE x8, 8*REGBYTES(sp)
    STORE x9, 9*REGBYTES(sp)
    STORE x10, 10*REGBYTES(sp)
    STORE x11, 11*REGBYTES(sp)
    STORE x12, 12*REGBYTES(sp)
    STORE x13, 13*REGBYTES(sp)
    STORE x14, 14*REGBYTES(sp)
    STORE x15, 15*REGBYTES(sp)
    STORE x16, 16*REGBYTES(sp)
    STORE x17, 17*REGBYTES(sp)
    STORE x18, 18*REGBYTES(sp)
    STORE x19, 19*REGBYTES(sp)
    STORE x20, 20*REGBYTES(sp)
    STORE x21, 21*REGBYTES(sp)
    STORE x22, 22*REGBYTES(sp)
    STORE x23, 23*REGBYTES(sp)
    STORE x24, 24*REGBYTES(sp)
    STORE x25, 25*REGBYTES(sp)
    STORE x26, 26*REGBYTES(sp)
    STORE x27, 27*REGBYTES(sp)
    STORE x28, 28*REGBYTES(sp)
    STORE x29, 29*REGBYTES(sp)
    STORE x30, 30*REGBYTES(sp)
    STORE x31, 31*REGBYTES(sp)

    # get sr, epc, tval, cause
    # Set sscratch register to 0, so that if a recursive exception
    # occurs, the exception vector knows it came from the kernel
    /*
     * s0 到 s4 的原值已被压栈，可以作为临时寄存器读取 CSR。现在把 sscratch 清零，
     * 由此让后续 S 态嵌套 trap 识别内核来源。保存 sstatus 用来恢复 SPP/SPIE 等状态，
     * 保存 sepc 用来选定返回指令；stval/scause 主要供 C 处理器判断故障地址和异常类别。
     */
    csrrw s0, sscratch, x0
    csrr s1, sstatus
    csrr s2, sepc
    csrr s3, 0x143
    csrr s4, scause

    STORE s0, 2*REGBYTES(sp)
    STORE s1, 32*REGBYTES(sp)
    STORE s2, 33*REGBYTES(sp)
    STORE s3, 34*REGBYTES(sp)
    STORE s4, 35*REGBYTES(sp)
    .endm

    /*
     * 【手册要求：恢复宏同时兼容 U 态和 S 态目标】Lab 3 只有内核上下文；Lab 5 需要
     * 从保存的 status 判断回到哪个模式。SPP=0 时设置 sscratch=帧底地址加 288，
     * 也就是内核栈顶，供下一次用户异常切栈。SPP=1 时沿用内核路径的 sscratch=0。
     * 先用临时寄存器写回 sstatus 和 sepc，随后恢复所有需要保存的通用寄存器，
     * sp 必须最后恢复，因为其余 LOAD 都用当前内核 sp 作为基址。
     */
    .macro RESTORE_ALL

    #lab3：填写你在lab3中实现的代码，并进行修改补充
    LOCAL _restore_regs
    LOAD t0, 32*REGBYTES(sp)
    LOAD t1, 33*REGBYTES(sp)
    csrw sstatus, t0
    csrw sepc, t1
    andi t0, t0, SSTATUS_SPP
    bnez t0, _restore_regs
    addi t1, sp, 36*REGBYTES
    csrw sscratch, t1
_restore_regs:
    LOAD x1, 1*REGBYTES(sp)
    LOAD x3, 3*REGBYTES(sp)
    LOAD x4, 4*REGBYTES(sp)
    LOAD x5, 5*REGBYTES(sp)
    LOAD x6, 6*REGBYTES(sp)
    LOAD x7, 7*REGBYTES(sp)
    LOAD x8, 8*REGBYTES(sp)
    LOAD x9, 9*REGBYTES(sp)
    LOAD x10, 10*REGBYTES(sp)
    LOAD x11, 11*REGBYTES(sp)
    LOAD x12, 12*REGBYTES(sp)
    LOAD x13, 13*REGBYTES(sp)
    LOAD x14, 14*REGBYTES(sp)
    LOAD x15, 15*REGBYTES(sp)
    LOAD x16, 16*REGBYTES(sp)
    LOAD x17, 17*REGBYTES(sp)
    LOAD x18, 18*REGBYTES(sp)
    LOAD x19, 19*REGBYTES(sp)
    LOAD x20, 20*REGBYTES(sp)
    LOAD x21, 21*REGBYTES(sp)
    LOAD x22, 22*REGBYTES(sp)
    LOAD x23, 23*REGBYTES(sp)
    LOAD x24, 24*REGBYTES(sp)
    LOAD x25, 25*REGBYTES(sp)
    LOAD x26, 26*REGBYTES(sp)
    LOAD x27, 27*REGBYTES(sp)
    LOAD x28, 28*REGBYTES(sp)
    LOAD x29, 29*REGBYTES(sp)
    LOAD x30, 30*REGBYTES(sp)
    LOAD x31, 31*REGBYTES(sp)
    LOAD x2, 2*REGBYTES(sp)
    .endm

    .globl __alltraps
/*
 * 【框架：汇编到 C】SAVE_ALL 完成后，sp 就是 struct trapframe 的地址。把这个指针放入 a0
 * 调用 trap。C 可能改变帧的 EPC、a0 或调度其他进程；当前执行流恢复后，以原内核栈上的帧
 * 为依据完成 __trapret。可以在 __alltraps 第一句处对照用户 sp 与 sscratch 的旧值。
 */
__alltraps:
    SAVE_ALL

    #lab3:填写你在lab3中实现的代码
    mv a0, sp
    call trap
    # sp should be the same as before "jal trap"

    .globl __trapret
/*
 * 【公共返回路径】RESTORE_ALL 完成寄存器和 CSR 的软件恢复；sret 再按 SPP
 * 恢复目标特权级，并从 sepc 取下一条指令。调试时将断点放在实际 sret 指令和 sepc
 * 指向的用户指令处，能够对照返回值 a0 与原用户 sp。旧版 QEMU 的单步表现可用下一地址
 * 硬件断点复核，报告保存了双 GDB 的实测记录。
 */
__trapret:
    RESTORE_ALL
    # return from supervisor call
    sret

    .globl forkrets
/*
 * 【框架：人工陷阱帧进入公共返回路径】a0 传入新进程 trapframe；把 sp 指到该帧后
 * 直接跳 __trapret。普通 fork、内核线程的首次运行以及首个用户 exec 都可用这个入口。
 * 目标模式和 EPC 由传入的帧决定。
 */
forkrets:
    # set stack to this new process's trapframe
    move sp, a0
    j __trapret
