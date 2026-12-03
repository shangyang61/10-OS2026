#include <stdio.h>
#include <ulib.h>

/*
 * 【框架用户样例】打印当前 PID 后调用用户库的页表展示入口。输出来自内核按 VMA
 * 遍历实际 PTE，因此能用来对照用户代码和已提交的栈页。用户程序自身并不遍历内核页表。
 */
int
main(void) {
    cprintf("I am %d, print pgdir.\n", getpid());
    print_pgdir();
    cprintf("pgdir pass.\n");
    return 0;
}
