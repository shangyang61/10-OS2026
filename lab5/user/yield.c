#include <ulib.h>
#include <stdio.h>

/*
 * 【框架用户样例】输出进程号后反复 yield 并打印迭代号，验证每次提出重调度后
 * 仍可回到同一程序的下一条指令。只有一个可运行用户进程时再次选中原任务也是预期行为。
 */
int
main(void) {
    int i;
    cprintf("Hello, I am process %d.\n", getpid());
    for (i = 0; i < 5; i ++) {
        yield();
        cprintf("Back in process %d, iteration %d.\n", getpid(), i);
    }
    cprintf("All done in process %d.\n", getpid());
    cprintf("yield pass.\n");
    return 0;
}
