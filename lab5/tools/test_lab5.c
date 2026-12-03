#include <defs.h>
#include <assert.h>
#include <error.h>
#include <proc.h>
#include <trap.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include <riscv.h>

extern void exception_handler(struct trapframe *tf);

static void lab5_pass(const char *name)
{
    cprintf("[Test %s] PASS\n", name);
}

/*
 * 内核自检在 boot 线程刚建好 idle 和 init 后运行，核对其 PID、父子关系、
 * 可调度状态及 init 首次运行的 ra/sp。此刻没有执行首个用户 ELF，
 * 因此旁边的用户样例负责覆盖从 exec 到 U 态的后续路径。
 */
void test_lab5_process_create(void)
{
    assert(current == idleproc);
    assert(idleproc != NULL && idleproc->pid == 0);
    assert(idleproc->state == PROC_RUNNABLE);
    assert(idleproc->mm == NULL && idleproc->tf == NULL);
    assert(initproc != NULL && initproc->pid == 1);
    assert(initproc->parent == idleproc);
    assert(initproc->state == PROC_RUNNABLE);
    assert(initproc->context.ra != 0 && initproc->context.sp != 0);
    lab5_pass("Process Create");
}

/*
 * 伪造 trapframe 调用 exception_handler，验证 ecall EPC 前移 4 字节、
 * getpid 的 a0 返回值，以及未注册编号的错误码。结束后恢复原 current->tf。
 * 这一自检覆盖 C 分发部分；汇编入口与真实 U/S 切换由用户样例和双 GDB 覆盖。
 */
void test_lab5_syscall(void)
{
    struct trapframe tf;
    struct trapframe *old = current->tf;
    memset(&tf, 0, sizeof(tf));
    tf.cause = CAUSE_USER_ECALL;
    tf.epc = 0x1000;
    tf.gpr.a0 = SYS_getpid;
    current->tf = &tf;
    exception_handler(&tf);
    assert(tf.epc == 0x1004);
    assert((int)tf.gpr.a0 == current->pid);
    tf.gpr.a0 = 0;
    exception_handler(&tf);
    assert((int)tf.gpr.a0 == -E_INVAL);
    current->tf = old;
    lab5_pass("Syscall");
}

/*
 * 直接调用进程控制接口，核对 yield 只提出重调度请求，以及非法 PID 的 kill/wait
 * 错误返回。真实的睡眠唤醒、调度切换与退出回收还需要运行 exit、spin、forktest 等样例。
 */
void test_lab5_process_control(void)
{
    current->need_resched = 0;
    assert(do_yield() == 0 && current->need_resched);
    current->need_resched = 0;

    assert(do_kill(-1) == -E_INVAL);
    assert(do_wait(-1, NULL) == -E_BAD_PROC);
    lab5_pass("Process Control");
}