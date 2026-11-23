# Lab4 AI 提示词

以下提示词按本次实验任务整理。每组包含给 AI 的实现要求和验收条件。[返回实验报告](实验报告.md)

## 共用要求

> 基于仓库中的 Lab4 模板，先阅读相关头文件、已有实现和评分用例，再按模块补齐代码。按 Lab2、Lab3 的接口移植物理页管理和陷阱处理。保留 LAB4 标记和已有接口，用 2411804、2411738、2412592 替换 YOUR CODE。说明改动理由、失败路径和可以通过哪些断言验证。

## 1. 虚拟内存页操作

**验收条件**　`page_insert` 成功时更新目标 PTE，并保持每个物理页的映射引用计数准确。重复插入同一页只更新权限，换页时释放旧映射的引用。中间页表分配失败返回 `-E_NO_MEM`。删除接口可重复调用。撤销和更新时执行地址对应的 `sfence.vma`。

~~~text
阅读 kern/mm/pmm.c、pmm.h、mmu.h 和现有的 check_pgdir。补齐 page_insert、page_remove 及其内部清理逻辑，保留 Lab4 标记和函数签名。

分别处理空槽、同页更新权限、换页三种情况，说明新旧物理页引用计数的变化。删除时调用 get_pte(pgdir, va, 0)，清除有效表项并同步 TLB，引用归零时回收物理页。目标没有有效映射时直接返回。

检查 get_pte 建表失败时的回滚：若本次已新建上一级表，撤销该表项并回收新分配的页。核对 Sv39 叶子权限，尤其是 W 与 R 的关系。给出最小改动，并用现有页表自检核对别名映射、换页和重复删除。
~~~

## 2. 进程创建与初始化

**验收条件**　PCB 初始状态为 `PROC_UNINIT`、PID 为 −1，默认使用内核根页表。启动执行流绑定到 PID 0 的 idle，继承启动栈。新线程获得独立内核栈、PID 和父指针，完成登记后进入 `PROC_RUNNABLE`。资源分配失败时按获取顺序逆向释放。

~~~text
阅读 kern/process/proc.c、proc.h、trap.h 和 kern/process/entry.S。实现 alloc_proc、proc_init、kernel_thread、do_fork、copy_thread 和 copy_mm，保留现有接口和 Lab4 标记。

先初始化 PCB、进程链表和 PID 哈希桶，再将启动现场登记为 PID 0 的 idleproc，让它复用 bootstack。调用 kernel_thread 创建 initproc，核对父进程、内核栈、共享页表及就绪状态。

按 RV64 约定构造初始陷阱帧，将线程函数和参数放入 s0、s1，将 epc 设为 kernel_thread_entry，并设置 SPP、SPIE、SIE。把陷阱帧复制到新线程自己的栈上，设置 context.ra、context.sp 和陷阱返回时使用的 sp。

do_fork 分配失败时按相反顺序释放资源。准备完成后，在本地中断保护下分配 PID、登记链表和哈希表，再把新线程置为可运行。说明 proc_init 后的断言如何验证 idle 和 init。
~~~

## 3. 进程调度与上下文切换

**验收条件**　空闲循环响应 `need_resched`。调度器从当前节点之后循环扫描，只选就绪线程，空闲线程负责兜底。切换期间保护 `current`、地址空间与寄存器现场的一致性。汇编寄存器布局与 `struct context` 对齐。

~~~text
阅读 kern/schedule/sched.c、kern/process/proc.c、switch.S、sync.h 和 trapentry.S。补齐 cpu_idle、schedule、proc_run 和 switch_to，保留现有调用关系和 Lab4 标记。

让 cpu_idle 在 need_resched 置位时触发调度。schedule 从当前节点之后向前循环扫描，idle 从表头开始，跳过表头和不可运行节点，找不到就回到 idle。核对清除 need_resched 和累计 runs 的时机。

在本地中断保护下更新 current。根页表改变时按 Sv39 格式写 satp 并刷新 TLB。让 switch_to 按 struct context 的布局保存旧线程的 ra、sp、s0 至 s11，再恢复新线程的对应寄存器。

逐步说明 init 首次经 forkret、forkrets、__trapret 和 sret 到达 kernel_thread_entry 的过程，并解释切回旧线程时如何从原调用处继续。用原有调度用例验证。
~~~

## 编译调试与复测

~~~text
在配置好 RISC-V 工具链的 os2026 虚拟机里单独使用 lab4 目录，运行 make grade 和 make qemu。记录三项评分和总分，核对普通启动的页表与 VMA 自检、init 的 PID 和输出、时钟节拍与退出状态。

若编译失败，先定位首个错误并核对调用方与接收方的类型。检查 kva2page 的地址参数和 kernel_thread 的线程回调签名，保留原有测试断言和评分规则。将整数与指针转换、指针类型不兼容和返回类型警告设为错误，重新执行两条命令，并报告得到的具体结果。
~~~
