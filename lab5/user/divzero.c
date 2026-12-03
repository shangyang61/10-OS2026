#include <stdio.h>
#include <ulib.h>

int zero;

/*
 * 【框架用户样例：架构语义差异】此评分样例期望当前 RISC-V 构建打印 value is -1。
 * 整数除法在 RV64 的零除场景有指令层面的商值语义；这里不能据 x86 经验直接推断
 * 必然出现除零异常。源码是测试夹具，C 层对除零的可移植语义与本次编译观测应分开说明。
 */
int
main(void) {
    cprintf("value is %d.\n", 1 / zero);
    panic("FAIL: T.T\n");
}
