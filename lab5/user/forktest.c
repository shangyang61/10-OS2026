#include <ulib.h>
#include <stdio.h>

const int max_child = 32;

/*
 * 【框架用户样例】在较短时间内创建一批子进程，随后统计成功回收的数量。
 * 大量进程同时使用 PCB、内核栈、用户页和页表，比只创建一个子进程更容易暴露
 * PID 发布、资源泄漏、队列链接及 wait 多收或少收的问题。
 */
int
main(void) {
    int n, pid;
    for (n = 0; n < max_child; n ++) {
        if ((pid = fork()) == 0) {
            cprintf("I am child %d\n", n);
            exit(0);
        }
        assert(pid > 0);
    }

    if (n > max_child) {
        panic("fork claimed to work %d times!\n", n);
    }

    for (; n > 0; n --) {
        if (wait() != 0) {
            panic("wait stopped early\n");
        }
    }

    if (wait() == 0) {
        panic("wait got too many\n");
    }

    cprintf("forktest pass.\n");
    return 0;
}
