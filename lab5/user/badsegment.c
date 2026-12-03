#include <stdio.h>
#include <ulib.h>

/* try to load the kernel's TSS selector into the DS register */

/*
 * 【框架移植样例】保留了 x86 分段/TSS 测试的来历。RISC-V 样例没有执行旧的 x86
 * 指令，当前进入用户库的 panic 收尾。评分据此检查程序已装入、最终内核回收与内存自检；
 * 不能据这个样例宣称实际测试了 RISC-V 的硬件分段。
 */
int
main(void) {
	// There is no such thing as TSS in RISC-V
    // asm volatile("movw $0x28,%ax; movw %ax,%ds");
    panic("FAIL: T.T\n");
}
