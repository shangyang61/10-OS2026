#include <unistd.h>
#include <proc.h>
#include <syscall.h>
#include <trap.h>
#include <stdio.h>
#include <pmm.h>
#include <error.h>
#include <vmm.h>


//lab5 function1 2411804 2411738 2412592
/*
 * 【手册模块一：系统调用适配层】一律接收按 ABI 解包的 uint64_t 数组，再按各内核接口
 * 转换参数类型。exit 使用退出码，fork 使用当前真实 trapframe 及默认 clone 参数，
 * wait 接收 pid 和可能为空的状态地址，exec 接收名称长度和 ELF 缓冲区长度；真正的用户
 * 指针检查在 do_wait/do_execve。yield 请求重调度，kill 通知目标终止，getpid 读取当前
 * PCB 的 PID。putc 把字符交给内核控制台，返回 0。将入口、分发和资源管理三层分开，
 * 能用 GDB 将 ABI 传参错误与进程逻辑错误分别定位。
 */
static int sys_exit(uint64_t arg[]) { return do_exit((int)arg[0]); }
static int sys_fork(uint64_t arg[]) { return do_fork(0, 0, current->tf); }
static int sys_wait(uint64_t arg[]) { return do_wait((int)arg[0], (int *)arg[1]); }
static int sys_exec(uint64_t arg[])
{
    return do_execve((const char *)arg[0], arg[1], (unsigned char *)arg[2], arg[3]);
}
static int sys_yield(uint64_t arg[]) { return do_yield(); }
static int sys_kill(uint64_t arg[]) { return do_kill((int)arg[0]); }
static int sys_getpid(uint64_t arg[]) { return current->pid; }
static int sys_putc(uint64_t arg[]) { cputchar((int)arg[0]); return 0; }
/*
 * 【补写：以实际用户叶项展示页表】只枚举当前 mm 的 VMA，按页遍历并打印已映射页的
 * VA、PA 和 PTE。VMA 中可能有未分配的延迟栈页，get_page 返回空时跳过，
 * 不会为了打印创建页表或数据页。观察程序段与用户栈的映射可联系 PTE 的 U/R/W/X 标志。
 */
static int sys_pgdir(uint64_t arg[])
{
    struct mm_struct *mm = current->mm;
    if (mm == NULL)
        return -E_INVAL;
    list_entry_t *head = &mm->mmap_list;
    for (list_entry_t *entry = list_next(head); entry != head; entry = list_next(entry)) {
        struct vma_struct *vma = le2vma(entry, list_link);
        for (uintptr_t va = vma->vm_start; va < vma->vm_end; va += PGSIZE) {
            pte_t *pte;
            struct Page *page = get_page(mm->pgdir, va, &pte);
            if (page != NULL)
                cprintf("va %016lx -> pa %016lx (pte %016lx)\n", va, page2pa(page), *pte);
        }
    }
    return 0;
}

/*
 * 用指定下标初始化生成稀疏系统调用表，下标来自共享的 libs/unistd.h。
 * 未绑定的编号在表内为空，表外编号也无效。新增接口要同时核对共享编号、用户包装函数的
 * 寄存器约定以及内核适配函数，避免同一数字在两侧表示不同含义。
 */
static int (*syscalls[])(uint64_t arg[]) = {
    [SYS_exit]              sys_exit,
    [SYS_fork]              sys_fork,
    [SYS_wait]              sys_wait,
    [SYS_exec]              sys_exec,
    [SYS_yield]             sys_yield,
    [SYS_kill]              sys_kill,
    [SYS_getpid]            sys_getpid,
    [SYS_putc]              sys_putc,
    [SYS_pgdir]             sys_pgdir,
};

#define NUM_SYSCALLS        ((sizeof(syscalls)) / (sizeof(syscalls[0])))



/*
 * 【补写：ABI 解码和返回值】实验 ABI 的 a0 在进入时是调用号、在离开时是结果，
 * a1–a5 装载至多五个参数。使用 uint64_t 编号保证负数位模式也无法绕过上界检查。
 * 先验编号小于元素数，再判断非空表项，失败统一写回 -E_INVAL。由汇编从原 trapframe
 * 恢复 a0，因此这里改保存值即可，直接修改正在执行 C 的 a0 不具有同样效果。
 * sys_putc 实测进入 a0=30、a1=73，返回 a0=0；sys_fork 的父结果是子 PID，
 * 子结果则在另一个 trapframe 中单独设置。
 */
void syscall(void)
{
    struct pushregs *regs = &current->tf->gpr;
    uint64_t number = regs->a0;
    uint64_t args[] = {regs->a1, regs->a2, regs->a3, regs->a4, regs->a5};
    int ret = -E_INVAL;
    if (number < NUM_SYSCALLS && syscalls[number] != NULL)
        ret = syscalls[number](args);
    regs->a0 = ret;
}
