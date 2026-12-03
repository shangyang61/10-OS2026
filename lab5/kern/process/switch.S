#include <riscv.h>

//lab4 请补充你在lab4中的代码
//LAB4 function3 2411804 2411738 2412592
#include <riscv.h>

    .text
    .globl switch_to
/*
 * 【继承 Lab 4：正常调度切换】a0 指向旧 context，a1 指向新 context。先把 ra、sp、
 * s0 到 s11 存入旧 PCB，再从新 PCB 逐项装回。末尾 ret 使用刚载入的 ra，因此执行流
 * 可以从另一个进程上次暂停处继续，也可以首次落到 forkret。此处不更换 satp，
 * 根页表切换由 proc_run 完成。用户态返回还需要 __trapret 处理整份用户寄存器帧。
 */
switch_to:
    STORE ra, 0*REGBYTES(a0)
    STORE sp, 1*REGBYTES(a0)
    STORE s0, 2*REGBYTES(a0)
    STORE s1, 3*REGBYTES(a0)
    STORE s2, 4*REGBYTES(a0)
    STORE s3, 5*REGBYTES(a0)
    STORE s4, 6*REGBYTES(a0)
    STORE s5, 7*REGBYTES(a0)
    STORE s6, 8*REGBYTES(a0)
    STORE s7, 9*REGBYTES(a0)
    STORE s8, 10*REGBYTES(a0)
    STORE s9, 11*REGBYTES(a0)
    STORE s10, 12*REGBYTES(a0)
    STORE s11, 13*REGBYTES(a0)

    LOAD  ra, 0*REGBYTES(a1)
    LOAD  sp, 1*REGBYTES(a1)
    LOAD  s0, 2*REGBYTES(a1)
    LOAD  s1, 3*REGBYTES(a1)
    LOAD  s2, 4*REGBYTES(a1)
    LOAD  s3, 5*REGBYTES(a1)
    LOAD  s4, 6*REGBYTES(a1)
    LOAD  s5, 7*REGBYTES(a1)
    LOAD  s6, 8*REGBYTES(a1)
    LOAD  s7, 9*REGBYTES(a1)
    LOAD  s8, 10*REGBYTES(a1)
    LOAD  s9, 11*REGBYTES(a1)
    LOAD  s10, 12*REGBYTES(a1)
    LOAD  s11, 13*REGBYTES(a1)
    ret
