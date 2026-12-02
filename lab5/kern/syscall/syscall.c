#include <unistd.h>
#include <proc.h>
#include <syscall.h>
#include <trap.h>
#include <stdio.h>
#include <pmm.h>
#include <error.h>
#include <vmm.h>


//lab5 function1 2411804 2411738 2412592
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
