#include <stdio.h>
#include <ulib.h>

/*
 * 【框架用户样例】从用户态执行简单打印，评分确认入口成功、控制台路径可用，
 * 以及 getpid 返回首个用户程序所处的 PID。它是排查 ELF 入口、用户栈和 syscall
 * 基础通路时开销较小的样例。
 */
int
main(void) {
    cprintf("Hello world!!.\n");
    cprintf("I am process %d.\n", getpid());
    cprintf("hello pass.\n");
    return 0;
}
