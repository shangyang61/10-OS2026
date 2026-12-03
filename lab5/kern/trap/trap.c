#include <defs.h>
#include <mmu.h>
#include <memlayout.h>
#include <clock.h>
#include <trap.h>
#include <riscv.h>
#include <stdio.h>
#include <assert.h>
#include <console.h>
#include <vmm.h>
#include <kdebug.h>
#include <unistd.h>
#include <syscall.h>
#include <error.h>
#include <sched.h>
#include <pmm.h>
#include <sync.h>
#include <string.h>
#include <sbi.h>

#define TICK_NUM 100

static void print_ticks()
{
    cprintf("%d ticks\n", TICK_NUM);
#ifdef DEBUG_GRADE
    cprintf("End of Test.\n");
    panic("EOT: kernel seems ok.");
#endif
}

/* idt_init - initialize IDT to each of the entry points in kern/trap/vectors.S */
/*
 * 【框架：建立 S 态 trap 入口】stvec 接收 __alltraps 的地址，sscratch=0 约定为
 * 当前运行在内核栈。来自 U 态时，返回路径会提前把内核栈顶写到 sscratch，下一次进入
 * trap 可以交换到可信内核栈。SUM 允许 S 态按需访问标有 U 的数据页，无法替代 VMA/PTE
 * 权限校验，也不会允许 S 态从用户页取指。状态位 scause、sepc 等由硬件先填；
 * 汇编还需要保存可能被 C 函数覆盖的通用寄存器。
 */
void idt_init(void)
{
    extern void __alltraps(void);
    /* Set sscratch register to 0, indicating to exception vector that we are
     * presently executing in the kernel */
    write_csr(sscratch, 0);
    /* Set the exception vector address */
    write_csr(stvec, &__alltraps);
    /* Allow kernel to access user memory */
    set_csr(sstatus, SSTATUS_SUM);
}

/* trap_in_kernel - test if trap happened in kernel */
/*
 * 读的是捕获帧的 SPP，表示 trap 发生前的模式。函数本身运行在 S 态，因此读取“当前
 * 运行模式”无法区分这次是来自 U 态的系统调用，还是 S 态内部异常。区分来源后才决定
 * 是否可以终止用户进程，以及是否在返回用户态前处理重调度和退出标记。
 */
bool trap_in_kernel(struct trapframe *tf)
{
    return (tf->status & SSTATUS_SPP) != 0;
}

/*
 * 【框架：诊断现场】逐项显示通用寄存器以及 status/epc/tval/cause。调试同步异常时，
 * EPC 指向导致异常的指令，tval 在页错误场景通常给出相关虚拟地址，cause 用来判断异常类别。
 * 打印辅助函数里的格式宽度用于展示，追踪 RV64 完整的高地址时仍可直接用 GDB 读取寄存器。
 */
void print_trapframe(struct trapframe *tf)
{
    cprintf("trapframe at %p\n", tf);
    // cprintf("trapframe at 0x%x\n", tf);
    print_regs(&tf->gpr);
    cprintf("  status   0x%08x\n", tf->status);
    cprintf("  epc      0x%08x\n", tf->epc);
    cprintf("  tval 0x%08x\n", tf->tval);
    cprintf("  cause    0x%08x\n", tf->cause);
}

void print_regs(struct pushregs *gpr)
{
    cprintf("  zero     0x%08x\n", gpr->zero);
    cprintf("  ra       0x%08x\n", gpr->ra);
    cprintf("  sp       0x%08x\n", gpr->sp);
    cprintf("  gp       0x%08x\n", gpr->gp);
    cprintf("  tp       0x%08x\n", gpr->tp);
    cprintf("  t0       0x%08x\n", gpr->t0);
    cprintf("  t1       0x%08x\n", gpr->t1);
    cprintf("  t2       0x%08x\n", gpr->t2);
    cprintf("  s0       0x%08x\n", gpr->s0);
    cprintf("  s1       0x%08x\n", gpr->s1);
    cprintf("  a0       0x%08x\n", gpr->a0);
    cprintf("  a1       0x%08x\n", gpr->a1);
    cprintf("  a2       0x%08x\n", gpr->a2);
    cprintf("  a3       0x%08x\n", gpr->a3);
    cprintf("  a4       0x%08x\n", gpr->a4);
    cprintf("  a5       0x%08x\n", gpr->a5);
    cprintf("  a6       0x%08x\n", gpr->a6);
    cprintf("  a7       0x%08x\n", gpr->a7);
    cprintf("  s2       0x%08x\n", gpr->s2);
    cprintf("  s3       0x%08x\n", gpr->s3);
    cprintf("  s4       0x%08x\n", gpr->s4);
    cprintf("  s5       0x%08x\n", gpr->s5);
    cprintf("  s6       0x%08x\n", gpr->s6);
    cprintf("  s7       0x%08x\n", gpr->s7);
    cprintf("  s8       0x%08x\n", gpr->s8);
    cprintf("  s9       0x%08x\n", gpr->s9);
    cprintf("  s10      0x%08x\n", gpr->s10);
    cprintf("  s11      0x%08x\n", gpr->s11);
    cprintf("  t3       0x%08x\n", gpr->t3);
    cprintf("  t4       0x%08x\n", gpr->t4);
    cprintf("  t5       0x%08x\n", gpr->t5);
    cprintf("  t6       0x%08x\n", gpr->t6);
}

extern struct mm_struct *check_mm_struct;

//lab3 请补充你在lab3中的代码
/*
 * 【复用 Lab 3 的 IRQ 分流】scause 最高位区分中断和同步异常，先屏蔽最高位，再按类型处理。
 * Lab 5 在 S 态时钟分支请求重调度，CPU 密集型的用户程序即使不调用 yield 也能让别的进程运行。
 * 时钟分支先重新设置下一次事件，ticks 记录已处理事件，每 TICK_NUM 次打印一次。
 * 其他中断分支主要提供分类和诊断输出，展示外设或软件中断与时间片事件的差异。
 */
void interrupt_handler(struct trapframe *tf) {
    uintptr_t cause = tf->cause & ~((uintptr_t)1 << (__riscv_xlen - 1));

    switch (cause) {
    case IRQ_U_SOFT:
        cprintf("User software interrupt\n");
        break;
    case IRQ_S_SOFT:
        cprintf("Supervisor software interrupt\n");
        break;
    case IRQ_H_SOFT:
        cprintf("Hypervisor software interrupt\n");
        break;
    case IRQ_M_SOFT:
        cprintf("Machine software interrupt\n");
        break;
    case IRQ_U_TIMER:
        cprintf("User timer interrupt\n");
        break;
    case IRQ_S_TIMER:
        clock_set_next_event();
        ticks++;
        if (current != NULL)
            current->need_resched = 1;
        if (ticks % TICK_NUM == 0) {
            print_ticks();

        }
        break;
    case IRQ_H_TIMER:
        cprintf("Hypervisor timer interrupt\n");
        break;
    case IRQ_M_TIMER:
        cprintf("Machine timer interrupt\n");
        break;
    case IRQ_U_EXT:
        cprintf("User external interrupt\n");
        break;
    case IRQ_S_EXT:
        cprintf("Supervisor external interrupt\n");
        break;
    case IRQ_H_EXT:
        cprintf("Hypervisor external interrupt\n");
        break;
    case IRQ_M_EXT:
        cprintf("Machine external interrupt\n");
        break;
    default:
        cprintf("Unknown interrupt: cause %lu\n", (unsigned long)cause);
        print_trapframe(tf);
        break;
    }
}


//lab5 function1 2411804 2411738 2412592 update exception_handler
/*
 * 【手册模块一：从硬件异常转换为内核服务】本实验采用 U 态 ecall。发生时硬件 sepc
 * 记录 ecall 自身；ecall 的指令编码长度固定为 4 字节，即使开启压缩扩展也一样。先将陷阱帧
 * EPC 前移再分发，fork 才会复制到正确的共同返回点。返回汇编将该字段写回硬件 sepc。
 * GDB 可复查本次实测 0x80012c 进入异常，分发器看到 tf.epc 为 0x800130。
 */
void exception_handler(struct trapframe *tf)
{
    if (tf->cause == CAUSE_USER_ECALL) {
        tf->epc += 4;
        syscall();
        return;
    }
    /*
     * 【用户态异常与延迟分配】COW 只针对用户写缺页且满足 COW 处理条件的映射。
     * 栈分支只为属于 VM_STACK、权限校验通过、尚未映射的用户页分配清零数据页；
     * 保护页和越界读取无法进入这一分配路径。处理成功时保留旧 EPC，sret 后重试原访存。
     * 其余用户异常结束当前进程。S 态的非法指令和断点保留 Lab 3 的演示性处理，
     * 依据半字低两位选择跳过 2 或 4 字节；其他未处理的 S 态异常会打印现场并 panic。
     */
    if (!trap_in_kernel(tf)) {
        struct mm_struct *mm = current->mm;
#ifdef LAB5_COW
        if (mm != NULL && tf->cause == CAUSE_STORE_PAGE_FAULT &&
            resolve_cow(mm, tf->tval) == 0)
            return;
#endif
        if (mm != NULL &&
            (tf->cause == CAUSE_LOAD_PAGE_FAULT || tf->cause == CAUSE_STORE_PAGE_FAULT)) {
            uintptr_t addr = ROUNDDOWN(tf->tval, PGSIZE);
            struct vma_struct *vma = find_vma(mm, addr);
            if (vma != NULL && (vma->vm_flags & VM_STACK) &&
                user_mem_check(mm, addr, PGSIZE, 1) &&
                get_page(mm->pgdir, addr, NULL) == NULL) {
                struct Page *page = pgdir_alloc_page(mm->pgdir, addr, PTE_U | PTE_R | PTE_W);
                if (page != NULL) {
                    memset(page2kva(page), 0, PGSIZE);
                    return;
                }
            }
        }
        do_exit(-E_KILLED);
    }
    if (tf->cause == CAUSE_ILLEGAL_INSTRUCTION || tf->cause == CAUSE_BREAKPOINT) {
        uint16_t instruction = *(const uint16_t *)tf->epc;
        tf->epc += (instruction & 3) == 3 ? 4 : 2;
        return;
    }
    print_trapframe(tf);
    panic("unexpected kernel exception");
}



/*
 * 【框架：统一入口的第一处分流】将 cause 解释为有符号 XLEN 值时，最高位为 1 的
 * 异步中断表现为负值。它和异常原因号共享一个 CSR；分流后，时钟与外设进入 IRQ 分支，
 * ecall、页故障和非法指令进入 exception_handler。
 */
static inline void trap_dispatch(struct trapframe *tf)
{
    if ((intptr_t)tf->cause < 0)
    {
        // interrupts
        interrupt_handler(tf);
    }
    else
    {
        // exceptions
        exception_handler(tf);
    }
}

/* *
 * trap - handles or dispatches an exception/interrupt. if and when trap() returns,
 * the code in kern/trap/trapentry.S restores the CPU state saved in the
 * trapframe and uses the sret instruction to return from the exception.
 * */
/*
 * 【框架：登记并恢复当前陷阱帧】C 入口拿到的 tf 位于当前内核栈。current 存在时，
 * 先保存旧指针，让系统调用和 do_fork 等函数通过 current->tf 访问本次真实现场。
 * 内部可能还有 S 态嵌套 trap，因此分发返回后还原原来的 tf 链。只有即将回到用户态时，
 * 检查 PF_EXITING 和 need_resched，避免在任意内核指令处开始用户生命周期收尾。
 * 若 schedule 暂时切到另一个进程，本次汇编返回会等当前执行流被再次选中后继续。
 */
void trap(struct trapframe *tf)
{
    // dispatch based on what type of trap occurred
    //    cputs("some trap");
    if (current == NULL)
    {
        trap_dispatch(tf);
    }
    else
    {
        struct trapframe *otf = current->tf;
        current->tf = tf;

        bool in_kernel = trap_in_kernel(tf);

        trap_dispatch(tf);

        current->tf = otf;
        if (!in_kernel)
        {
            if (current->flags & PF_EXITING)
            {
                do_exit(-E_KILLED);
            }
            if (current->need_resched)
            {
                schedule();
            }
        }
    }
}
