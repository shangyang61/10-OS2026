.text
.globl _start
/*
 * 【框架：用户 ELF 的第一条指令】load_icode 设置的 EPC 指向用户链接器入口。
 * 此处调用用户运行库 umain。umain 调用样例 main 并交给 exit 收尾。
 * 如果执行流意外返回到汇编，末尾相对跳转使它停留在固定位置，便于诊断。
 */
_start:
    # call user-program function
    call umain
1:  j 1b
