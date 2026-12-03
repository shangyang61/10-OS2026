#include <stdio.h>
#include <ulib.h>

int magic = -0x10384;

/*
 * 【框架用户样例】fork 后用返回值区分父子。子进程执行多次 yield 再退出并提供 magic，
 * 父通过 waitpid 获得原样的有符号退出码。随后再次等待应失败，说明已回收同一子进程。
 * 这是默认启动样例，也用于双 GDB 的首个输出字符。答辩时可先讲第一次 a0 的分支，
 * 再讲父进程如何可能进入等待睡眠、子进程退出如何通知它。
 */
int
main(void) {
    int pid, code;
    cprintf("I am the parent. Forking the child...\n");
    if ((pid = fork()) == 0) {
        cprintf("I am the child.\n");
        yield();
        yield();
        yield();
        yield();
        yield();
        yield();
        yield();
        exit(magic);
    }
    else {
        cprintf("I am parent, fork a child pid %d\n",pid);
    }
    assert(pid > 0);
    cprintf("I am the parent, waiting now..\n");

    assert(waitpid(pid, &code) == 0 && code == magic);
    assert(waitpid(pid, &code) != 0 && wait() != 0);
    cprintf("waitpid %d ok.\n", pid);

    cprintf("exit pass.\n");
    return 0;
}
