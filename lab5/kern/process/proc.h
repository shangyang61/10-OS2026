#ifndef __KERN_PROCESS_PROC_H__
#define __KERN_PROCESS_PROC_H__

#include <defs.h>
#include <list.h>
#include <trap.h>
#include <memlayout.h>

// process's state in his life cycle
/*
 * 【框架：进程状态机】UNINIT 是创建过程中的暂态，wakeup_proc 发布 RUNNABLE。
 * 此单核调度模型中正在执行的任务也使用 RUNNABLE，current 指明此刻的运行者。
 * do_wait 可使父进程 SLEEPING；子退出或 kill 可触发唤醒。do_exit 把结束执行的
 * 进程置成 ZOMBIE，父 wait 才会摘除并释放最后的 PCB 和内核栈。
 */
enum proc_state
{
    PROC_UNINIT = 0, // uninitialized
    PROC_SLEEPING,   // sleeping
    PROC_RUNNABLE,   // runnable(maybe running)
    PROC_ZOMBIE,     // almost dead, and wait parent proc to reclaim his resource
};

/*
 * 【框架：内核切换现场】与 switch.S 的槽顺序绑定。ra、sp 与 s0-s11 足以恢复
 * 在内核函数调用边界暂停的执行流，其他临时寄存器由编译器的 ABI 负责。
 * trapframe 记录中断可发生在任意指令处时需要保存的完整 GPR 和相关 CSR。
 */
struct context
{
    uintptr_t ra;
    uintptr_t sp;
    uintptr_t s0;
    uintptr_t s1;
    uintptr_t s2;
    uintptr_t s3;
    uintptr_t s4;
    uintptr_t s5;
    uintptr_t s6;
    uintptr_t s7;
    uintptr_t s8;
    uintptr_t s9;
    uintptr_t s10;
    uintptr_t s11;
};

#define PROC_NAME_LEN 15
#define MAX_PROCESS 4096
#define MAX_PID (MAX_PROCESS * 2)

extern list_entry_t proc_list;

/*
 * 【框架：PCB 的多重职责】state/pid/runs 供调度和识别；kstack/context/tf 供执行恢复；
 * mm 与 pgdir 分别指向可读的地址空间描述符和供硬件使用的根页表物理基址。
 * list_link、hash_link 允许同时进入全局链和 PID 哈希；cptr 是最年轻子进程，
 * optr 与 yptr 串起同父兄弟。exit_code、wait_state、flags 协调子进程回收和延迟退出。
 */
struct proc_struct
{
    enum proc_state state;                  // Process state
    int pid;                                // Process ID
    int runs;                               // the running times of Proces
    uintptr_t kstack;                       // Process kernel stack
    volatile bool need_resched;             // bool value: need to be rescheduled to release CPU?
    struct proc_struct *parent;             // the parent process
    struct mm_struct *mm;                   // Process's memory management field
    struct context context;                 // Switch here to run process
    struct trapframe *tf;                   // Trap frame for current interrupt
    uintptr_t pgdir;                        // the base addr of Page Directroy Table(PDT)
    uint32_t flags;                         // Process flag
    char name[PROC_NAME_LEN + 1];           // Process name
    list_entry_t list_link;                 // Process link list
    list_entry_t hash_link;                 // Process hash list
    int exit_code;                          // exit code (be sent to parent proc)
    uint32_t wait_state;                    // waiting state
    struct proc_struct *cptr, *yptr, *optr; // relations between processes
};

#define PF_EXITING 0x00000001 // getting shutdown

#define WT_CHILD (0x00000001 | WT_INTERRUPTED)
#define WT_INTERRUPTED 0x80000000 // the wait state could be interrupted

#define le2proc(le, member) \
    to_struct((le), struct proc_struct, member)

extern struct proc_struct *idleproc, *initproc, *current;

void proc_init(void);
void proc_run(struct proc_struct *proc);
int kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags);

char *set_proc_name(struct proc_struct *proc, const char *name);
char *get_proc_name(struct proc_struct *proc);
void cpu_idle(void) __attribute__((noreturn));

struct proc_struct *find_proc(int pid);
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf);
int do_exit(int error_code);
int do_yield(void);
int do_execve(const char *name, size_t len, unsigned char *binary, size_t size);
int do_wait(int pid, int *code_store);
int do_kill(int pid);
#endif /* !__KERN_PROCESS_PROC_H__ */
