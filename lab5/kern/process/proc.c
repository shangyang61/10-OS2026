#include <proc.h>
#include <kmalloc.h>
#include <string.h>
#include <sync.h>
#include <pmm.h>
#include <error.h>
#include <sched.h>
#include <elf.h>
#include <vmm.h>
#include <trap.h>
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <unistd.h>
#include <riscv.h>

/* ------------- process/thread mechanism design&implementation -------------
(an simplified Linux process/thread mechanism )
introduction:
  ucore implements a simple process/thread mechanism. process contains the independent memory sapce, at least one threads
for execution, the kernel data(for management), processor state (for context switch), files(in lab6), etc. ucore needs to
manage all these details efficiently. In ucore, a thread is just a special kind of process(share process's memory).
------------------------------
process state       :     meaning               -- reason
    PROC_UNINIT     :   uninitialized           -- alloc_proc
    PROC_SLEEPING   :   sleeping                -- try_free_pages, do_wait, do_sleep
    PROC_RUNNABLE   :   runnable(maybe running) -- proc_init, wakeup_proc,
    PROC_ZOMBIE     :   almost dead             -- do_exit

-----------------------------
process state changing:

  alloc_proc                                 RUNNING
      +                                   +--<----<--+
      +                                   + proc_run +
      V                                   +-->---->--+
PROC_UNINIT -- proc_init/wakeup_proc --> PROC_RUNNABLE -- try_free_pages/do_wait/do_sleep --> PROC_SLEEPING --
                                           A      +                                                           +
                                           |      +--- do_exit --> PROC_ZOMBIE                                +
                                           +                                                                  +
                                           -----------------------wakeup_proc----------------------------------
-----------------------------
process relations
parent:           proc->parent  (proc is children)
children:         proc->cptr    (proc is parent)
older sibling:    proc->optr    (proc is younger sibling)
younger sibling:  proc->yptr    (proc is older sibling)
-----------------------------
related syscall for process:
SYS_exit        : process exit,                           -->do_exit
SYS_fork        : create child process, dup mm            -->do_fork-->wakeup_proc
SYS_wait        : wait process                            -->do_wait
SYS_exec        : after fork, process execute a program   -->load a program and refresh the mm
SYS_clone       : create child thread                     -->do_fork-->wakeup_proc
SYS_yield       : process flag itself need resecheduling, -- proc->need_sched=1, then scheduler will rescheule this process
SYS_sleep       : process sleep                           -->do_sleep
SYS_kill        : kill process                            -->do_kill-->proc->flags |= PF_EXITING
                                                                 -->wakeup_proc-->do_wait-->do_exit
SYS_getpid      : get the process's pid

*/

// the process set's list
list_entry_t proc_list;

#define HASH_SHIFT 10
#define HASH_LIST_SIZE (1 << HASH_SHIFT)
#define pid_hashfn(x) (hash32(x, HASH_SHIFT))

// has list for process set based on pid
static list_entry_t hash_list[HASH_LIST_SIZE];

// idle proc
struct proc_struct *idleproc = NULL;
// init proc
struct proc_struct *initproc = NULL;
// current proc
struct proc_struct *current = NULL;

static int nr_process = 0;

void kernel_thread_entry(void);
void forkrets(struct trapframe *tf);
void switch_to(struct context *from, struct context *to);

//lab4 请补充你在lab4中的代码

//lab5 function2 2411804 2411738 2412592 update alloc_proc
/*
 * 【手册模块二：分配进程控制块】Lab 4 的进程可以只有内核执行上下文；Lab 5
 * 沿用 alloc_proc，再增加用户地址空间、父子关系和退出等待所需字段的初始化。清零整个 PCB
 * 会将 mm、parent、tf、子女和兄弟指针设为空，也会清掉 runs、need_resched、flags、wait_state
 * 和 context。pid=-1 表示尚未发布，PROC_UNINIT 表示调度器不可选中。页表物理基址先取公共
 * boot_pgdir_pa，使纯内核线程可以运行。两条链表节点分别初始化，之后由 PID 哈希和全局进程链使用。
 * 答辩时可检查 PCB 刚分配后的字段，再比较 idle、init 和 fork 子进程如何在后续步骤填入不同值。
 */
static struct proc_struct *alloc_proc(void)
{
    struct proc_struct *proc = kmalloc(sizeof(*proc));
    if (proc != NULL) {
        memset(proc, 0, sizeof(*proc));
        proc->state = PROC_UNINIT;
        proc->pid = -1;
        proc->pgdir = boot_pgdir_pa;
        list_init(&proc->list_link);
        list_init(&proc->hash_link);
    }
    return proc;
}


// set_proc_name - set the name of proc
char *
set_proc_name(struct proc_struct *proc, const char *name)
{
    memset(proc->name, 0, sizeof(proc->name));
    return memcpy(proc->name, name, strnlen(name, PROC_NAME_LEN));
}

// get_proc_name - get the name of proc
char *
get_proc_name(struct proc_struct *proc)
{
    static char name[PROC_NAME_LEN + 1];
    memset(name, 0, sizeof(name));
    return memcpy(name, proc->name, PROC_NAME_LEN);
}

// set_links - set the relation links of process
/*
 * 【框架：两类进程组织】proc_list 供调度器枚举，父进程的 cptr/optr 链供 wait 枚举。
 * 同一个进程可以同时出现在这两套结构中。新子进程插在父进程的子女表头，optr 指向较早出生的
 * 兄弟，旧表头的 yptr 回指新节点。nr_process 与全局链成员的变化在这里一起维护。
 * 调用者应关本地中断，并在 pid、内核栈和地址空间准备完整后再调用。
 */
static void
set_links(struct proc_struct *proc)
{
    list_add(&proc_list, &(proc->list_link));
    proc->yptr = NULL;
    if ((proc->optr = proc->parent->cptr) != NULL)
    {
        proc->optr->yptr = proc;
    }
    proc->parent->cptr = proc;
    nr_process++;
}

// remove_links - clean the relation links of process
/*
 * 【框架：撤销可见性】摘除时先离开全局链，再修复兄弟的双向链接。如果 yptr 为空，
 * 当前节点是父进程的子女表头，需要移动父进程的 cptr。这里仅维护结构与计数。释放 PCB
 * 和内核栈由已经确认目标是僵尸态的 do_wait 负责。PID 哈希需要通过 unhash_proc 单独摘除。
 */
static void
remove_links(struct proc_struct *proc)
{
    list_del(&(proc->list_link));
    if (proc->optr != NULL)
    {
        proc->optr->yptr = proc->yptr;
    }
    if (proc->yptr != NULL)
    {
        proc->yptr->optr = proc->optr;
    }
    else
    {
        proc->parent->cptr = proc->optr;
    }
    nr_process--;
}

// get_pid - alloc a unique pid for process
/*
 * 【框架：分配 PID】last_pid 是最近发出的编号，next_safe 是已知的下一个占用边界。
 * 在安全编号区间内向前递增，遇到边界或回绕到 1 时扫描进程链。PID 0 预留给 idle；
 * 还没被 wait 回收的僵尸进程仍占用自己的 PID。因此仅观察到一个进程已退出不足以判断该 PID
 * 可以复用。PID 哈希用于按号查找，PID 分配和插入由 do_fork 在同一关中断区间完成。
 */
static int
get_pid(void)
{
    static_assert(MAX_PID > MAX_PROCESS);
    struct proc_struct *proc;
    list_entry_t *list = &proc_list, *le;
    static int next_safe = MAX_PID, last_pid = MAX_PID;
    if (++last_pid >= MAX_PID)
    {
        last_pid = 1;
        goto inside;
    }
    if (last_pid >= next_safe)
    {
    inside:
        next_safe = MAX_PID;
    repeat:
        le = list;
        while ((le = list_next(le)) != list)
        {
            proc = le2proc(le, list_link);
            if (proc->pid == last_pid)
            {
                if (++last_pid >= next_safe)
                {
                    if (last_pid >= MAX_PID)
                    {
                        last_pid = 1;
                    }
                    next_safe = MAX_PID;
                    goto repeat;
                }
            }
            else if (proc->pid > last_pid && next_safe > proc->pid)
            {
                next_safe = proc->pid;
            }
        }
    }
    return last_pid;
}






// forkret -- the first kernel entry point of a new thread/process
// NOTE: the addr of forkret is setted in copy_thread function
//       after switch_to, the current proc will execute here.
/*
 * 【框架：新进程的首次执行入口】普通上下文切换从 switch_to 的 ret 恢复到 context.ra。
 * 新进程此前没有进入过调度器，copy_thread 预先把 context.ra 写成 forkret 的地址。这里将
 * 新进程的 trapframe 交给汇编 forkrets，后者跳进公共的 __trapret。用户子进程由 sret 返回
 * U 态，内核线程则按准备好的 SPP 和 EPC 落到 kernel_thread_entry。
 */
static void
forkret(void)
{
    forkrets(current->tf);
}

// hash_proc - add proc into proc hash_list
static void
hash_proc(struct proc_struct *proc)
{
    list_add(hash_list + pid_hashfn(proc->pid), &(proc->hash_link));
}

// unhash_proc - delete proc from proc hash_list
static void
unhash_proc(struct proc_struct *proc)
{
    list_del(&(proc->hash_link));
}

// find_proc - find proc frome proc hash_list according to pid
struct proc_struct *
find_proc(int pid)
{
    if (0 < pid && pid < MAX_PID)
    {
        list_entry_t *list = hash_list + pid_hashfn(pid), *le = list;
        while ((le = list_next(le)) != list)
        {
            struct proc_struct *proc = le2proc(le, hash_link);
            if (proc->pid == pid)
            {
                return proc;
            }
        }
    }
    return NULL;
}

//lab5 function2 2411804 2411738 2412592 update kernel_thread
/*
 * 【由 Lab 4 继承：构造内核线程的现场】把函数和实参分别填进 s0、s1，供
 * kernel_thread_entry 协议使用。记录 gp，并将 EPC 设为汇编入口。保留 SPP=S，使 sret 后
 * 仍运行在 S 态。SPIE 供 sret 恢复中断状态，SIE 在伪造现场中保持关闭。
 * kernel_thread 复用 do_fork，CLONE_VM 表示有旧地址空间时共享它。启动阶段的 idle、init
 * 和过渡线程起初用公共内核页表。用户 fork 的返回 EPC 和用户 sp 来自真实陷阱帧。
 */
int
kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags)
{
    struct trapframe tf;
    memset(&tf, 0, sizeof(tf));
    tf.gpr.s0 = (uintptr_t)fn;
    tf.gpr.s1 = (uintptr_t)arg;
    asm volatile("mv %0, gp" : "=r"(tf.gpr.gp));
    tf.status = (read_csr(sstatus) | SSTATUS_SPP | SSTATUS_SPIE) & ~SSTATUS_SIE;
    tf.epc = (uintptr_t)kernel_thread_entry;
    return do_fork(clone_flags | CLONE_VM, 0, &tf);
}


// setup_kstack - alloc pages with size KSTACKPAGE as process kernel stack
/*
 * 【框架：为执行流留出内核栈】每个新线程都拥有 KSTACKPAGE 个连续物理页作为独立内核栈。
 * kstack 保存内核直映虚拟地址，栈向低地址增长，最高处预留 trapframe。即使两个线程
 * 通过 CLONE_VM 共享 mm，也需要各自的 S 态栈和 context。idle 使用汇编启动栈，走特殊初始化。
 */
static int
setup_kstack(struct proc_struct *proc)
{
    struct Page *page = alloc_pages(KSTACKPAGE);
    if (page != NULL)
    {
        proc->kstack = (uintptr_t)page2kva(page);
        return 0;
    }
    return -E_NO_MEM;
}

// put_kstack - free the memory space of process kernel stack
static void
put_kstack(struct proc_struct *proc)
{
    free_pages(kva2page((void *)(proc->kstack)), KSTACKPAGE);
}

// setup_pgdir - alloc one page as PDT
/*
 * 【框架：从内核根页表派生新根】分配一个物理页，并用内核直映地址作为 C 可访问的根表指针。
 * 复制 boot_pgdir_va 的根表内容后，高地址的内核条目仍引用公共的下级内核页表。随后由
 * ELF 装载器或 fork 在用户地址部分创建进程自己的映射。mm->pgdir 保存虚拟指针；
 * proc->pgdir 保存可用于 satp 的物理地址，后续还需右移得到物理页号。
 */
static int
setup_pgdir(struct mm_struct *mm)
{
    struct Page *page;
    if ((page = alloc_page()) == NULL)
    {
        return -E_NO_MEM;
    }
    pde_t *pgdir = page2kva(page);
    memcpy(pgdir, boot_pgdir_va, PGSIZE);

    mm->pgdir = pgdir;
    return 0;
}

// put_pgdir - free the memory space of PDT
static void
put_pgdir(struct mm_struct *mm)
{
    free_page(kva2page(mm->pgdir));
}

//lab5 function3 2411804 2411738 2412592 update copy_mm
/*
 * 【手册模块三：区分无用户映射、共享和独立地址空间】旧 mm 为空时保留 alloc_proc
 * 设定的公共内核页表。CLONE_VM 路径只增加旧 mm 的引用计数，多个 PCB 继续引用同一个根表；
 * 普通 fork 创建新 mm 和新根表，再调用 dup_mmap 遍历 VMA。本文件负责进程与 mm 的归属，
 * vmm.c 负责区间与整体回收，pmm.c 负责页映射、物理页分配和引用计数。
 * 普通模式逐页拷贝，COW 编译模式为原本可写的用户页建立受保护的共享映射。
 * 给旧 mm 加锁使复制有清晰的地址空间操作边界。失败时按已取得的资源回滚；新 mm 只有完全
 * 准备好后才增加引用数并交给子进程。共享 mm 的计数与 COW 页的 page_ref 分属两个层次。
 */
static int copy_mm(uint32_t clone_flags, struct proc_struct *proc)
{
    struct mm_struct *old = current->mm;
    if (old == NULL)
        return 0;

    struct mm_struct *mm = old;
    if (!(clone_flags & CLONE_VM)) {
        mm = mm_create();
        if (mm == NULL)
            return -E_NO_MEM;
        int ret = setup_pgdir(mm);
        if (ret == 0) {
            lock_mm(old);
            ret = dup_mmap(mm, old);
            unlock_mm(old);
            if (ret != 0) {
                exit_mmap(mm);
                put_pgdir(mm);
            }
        }
        if (ret != 0) {
            mm_destroy(mm);
            return ret;
        }
    }
    mm_count_inc(mm);
    proc->mm = mm;
    proc->pgdir = PADDR(mm->pgdir);
    return 0;
}



//lab5 function2 2411804 2411738 2412592
/*
 * 【补写：用户缓冲区校验】先让 user_mem_check 判断整个字节范围的 VMA 权限；
 * 随后从首字节所在页向后验证 PTE 确实存在、带有 PTE_U 并满足 R/W。栈的 VMA 已建立但物理页
 * 尚未按需分配时，只看 VMA 会误以为可以直接解引用。COW 模式下，原本可写的 VMA 可能对应
 * 暂时只读的叶项，这里允许带 PTE_COW 的页通过写资格筛选，实际写入前还要 resolve_cow。
 * mm 为空时处于内核线程调用路径，user_mem_check 对内核地址区间进行检查。
 */
static bool mapped_buffer(struct mm_struct *mm, uintptr_t addr, size_t size, bool write)
{
    if (!user_mem_check(mm, addr, size, write))
        return 0;
    if (mm == NULL)
        return 1;
    for (uintptr_t va = ROUNDDOWN(addr, PGSIZE); va < addr + size; va += PGSIZE) {
        pte_t *pte;
        if (get_page(mm->pgdir, va, &pte) == NULL || !(*pte & PTE_U))
            return 0;
        pte_t permission = write ? PTE_W : PTE_R;
#ifdef LAB5_COW
        if (write)
            permission |= PTE_COW;
#endif
        if (!(*pte & permission))
            return 0;
    }
    return 1;
}

/*
 * 【补写：地址空间引用和销毁顺序】只有 mm 引用归零的最后一个使用者能释放映射。
 * exit_mmap 先解映射数据页，再回收空的下级页表，随后 put_pgdir 归还根页，mm_destroy
 * 释放 VMA 与 mm 元数据。切换到替代页表并刷新 TLB 是调用者的责任；CPU 仍使用某个根表时
 * 释放它，下一次取指或读写可能访问已经被重用的页表内存。
 */
static void drop_mm(struct mm_struct *mm)
{
    if (mm != NULL && mm_count_dec(mm) == 0) {
        exit_mmap(mm);
        put_pgdir(mm);
        mm_destroy(mm);
    }
}

/*
 * 【手册模块二：创建可运行的第一个用户程序】入口接收 ELF 文件字节及长度。
 * 内核链接时已将 ELF 整体嵌入镜像，虚拟机启动时将镜像装入物理内存；这里才根据程序头构造
 * 用户虚拟内存，并把文件段内容复制到用户地址空间对应物理页。ELF 文件在内核镜像内的字节
 * 位置、p_va 指定的用户虚拟地址、所分配的物理页是三套地址。普通操作系统通常由文件系统
 * 打开可执行文件，再按其装载策略映射与调页；本实验使用编译时内嵌样例，聚焦进程与用户态。
 * 此函数先建新表，校验齐备后一次切换，失败路径仍可在旧上下文中返回错误。
 */
static int load_icode(unsigned char *binary, size_t size)
{
    if (size < sizeof(struct elfhdr))
        return -E_INVAL;

    /*
     * ELF 头给出入口、程序头表起点与项数。先 memcpy 到对齐的本地结构，再检查 magic、
     * 程序头项大小和表范围。用“剩余字节除以项大小”比较项数，可避免在检查前用大值做乘法
     * 或加法而回绕。装载使用程序头 PT_LOAD；诸如调试信息的节表主要给链接器和 GDB 使用。
     * 本教学加载器支持框架生成的静态 ELF，未完整实现 Linux ELF ABI、动态链接或参数栈。
     */
    struct elfhdr elf;
    memcpy(&elf, binary, sizeof(elf));
    if (elf.e_magic != ELF_MAGIC || elf.e_phentsize != sizeof(struct proghdr) ||
        elf.e_phoff > size || elf.e_phnum > (size - elf.e_phoff) / sizeof(struct proghdr))
        return -E_INVAL;

    struct mm_struct *mm = mm_create();
    if (mm == NULL)
        return -E_NO_MEM;
    int ret = setup_pgdir(mm);
    if (ret != 0)
        goto destroy;

    for (size_t i = 0; i < elf.e_phnum; i++) {
        struct proghdr ph;
        memcpy(&ph, binary + elf.e_phoff + i * sizeof(ph), sizeof(ph));
        if (ph.p_type != ELF_PT_LOAD || (ph.p_memsz == 0 && ph.p_filesz == 0))
            continue;

        ret = -E_INVAL;
        /*
         * p_filesz 是 ELF 内实际保存的字节数，p_memsz 是内存中需要占用的长度。两者的差
         * 常来自 BSS。检查保证文件区间位于缓冲区内，内存段不会侵入预留的用户栈区。先判断起始值，
         * 再用减法比较长度，以免 addr+len 已经回绕才被检查。下面分别生成 VMA 标志与硬件 PTE
         * 权限；ELF 可写段也具备读权限，符合这里的 RISC-V 叶项权限组合。
         */
        if (ph.p_filesz > ph.p_memsz || ph.p_offset > size ||
            ph.p_filesz > size - ph.p_offset || ph.p_va >= USTACKTOP - USTACKSIZE ||
            ph.p_memsz > USTACKTOP - USTACKSIZE - ph.p_va)
            goto unmap;

        uint32_t flags = 0, perm = PTE_U;
        if (ph.p_flags & (ELF_PF_R | ELF_PF_W)) {
            flags |= VM_READ;
            perm |= PTE_R;
        }
        if (ph.p_flags & ELF_PF_W) {
            flags |= VM_WRITE;
            perm |= PTE_W;
        }
        if (ph.p_flags & ELF_PF_X) {
            flags |= VM_EXEC;
            perm |= PTE_X;
        }
        if (flags == 0)
            goto unmap;
        ret = mm_map(mm, ph.p_va, ph.p_memsz, flags, NULL);
        if (ret != 0)
            goto unmap;
        /*
         * 页内装载取物理页所对应的虚拟区间与 [p_va, p_va+p_filesz) 的交集。
         * 例如 p_va 位于页首后 0x20，复制目标应从页内 0x20 开始。先把整页清零，保证 BSS、
         * 首尾未覆盖字节以及新分配页中的旧内容都不会残留。p_filesz 为零时只清零。
         * 通过 page2kva 得到的内核直映地址写入，即使 ELF 段的最终用户映射含只读权限也能初始化。
         */
        uintptr_t file_end = ph.p_va + ph.p_filesz;
        for (uintptr_t va = ROUNDDOWN(ph.p_va, PGSIZE); va < ph.p_va + ph.p_memsz; va += PGSIZE) {
            struct Page *page = pgdir_alloc_page(mm->pgdir, va, perm);
            if (page == NULL) {
                ret = -E_NO_MEM;
                goto unmap;
            }
            char *data = page2kva(page);
            memset(data, 0, PGSIZE);
            uintptr_t start = va > ph.p_va ? va : ph.p_va;
            uintptr_t end = va + PGSIZE < file_end ? va + PGSIZE : file_end;
            if (start < end)
                memcpy(data + (start - va), binary + ph.p_offset + (start - ph.p_va), end - start);
        }
    }

    /*
     * 入口必须落在允许执行的 VMA。栈只登记 [USTACKTOP-USTACKSIZE, USTACKTOP)，
     * 初始 sp 指向区间上界，第一次调用压栈时向低地址触发缺页；保护页由 user_mem_check 拒绝。
     * 全部检查通过后才提交新 mm、切 satp、刷新 TLB、释放旧 mm。旧二进制缓冲区可能在旧 mm 内，
     * 所以复制必须在这之前完成。最后清空 trapframe，sp 指向新栈，EPC 指向 ELF 入口，
     * SPP 清零令 sret 进入用户态；SPIE 影响返回后的中断状态，SUM 供后续 S 态访问用户缓冲区。
     */
    struct vma_struct *entry = find_vma(mm, elf.e_entry);
    if (entry == NULL || elf.e_entry < entry->vm_start || !(entry->vm_flags & VM_EXEC)) {
        ret = -E_INVAL;
        goto unmap;
    }
    ret = mm_map(mm, USTACKTOP - USTACKSIZE, USTACKSIZE, VM_READ | VM_WRITE | VM_STACK, NULL);
    if (ret != 0)
        goto unmap;

    struct mm_struct *old = current->mm;
    mm_count_inc(mm);
    current->mm = mm;
    current->pgdir = PADDR(mm->pgdir);
    lsatp(current->pgdir);
    flush_tlb();
    drop_mm(old);

    struct trapframe *tf = current->tf;
    memset(tf, 0, sizeof(*tf));
    tf->gpr.sp = USTACKTOP;
    tf->epc = elf.e_entry;
    tf->status = SSTATUS_SPIE | SSTATUS_SUM;
    return 0;

unmap:
    exit_mmap(mm);
    put_pgdir(mm);
destroy:
    mm_destroy(mm);
    return ret;
}

/*
 * 【补写：执行新程序】exec 更新当前 PCB 的程序名、地址空间和返回现场，PID 与父子关系
 * 继续保留。用户路径经 sys_exec 进入，首次启动路径经 kernel_execve 进入。名称最多复制
 * PROC_NAME_LEN 字节并由零初始化缓冲区收尾，先留在当前内核栈，便于切换页表后仍可设置名称。
 * 用户指针先验证再读取，装载失败直接返回负错误码，装载成功的下一条用户指令位于新 ELF 入口。
 */
int do_execve(const char *name, size_t len, unsigned char *binary, size_t size)
{
    struct mm_struct *mm = current->mm;
    char saved[PROC_NAME_LEN + 1] = {0};
    if (len > PROC_NAME_LEN)
        len = PROC_NAME_LEN;
    if (len != 0) {
        if (!mapped_buffer(mm, (uintptr_t)name, len, 0))
            return -E_INVAL;
        memcpy(saved, name, len);
    }
    if (!mapped_buffer(mm, (uintptr_t)binary, size, 0))
        return -E_INVAL;
    int ret = load_icode(binary, size);
    if (ret == 0)
        set_proc_name(current, saved);
    return ret;
}

/*
 * 【手册模块二与模块四：等待和回收】pid=0 等任一个子进程，正 PID 先经哈希查找，
 * 仍必须核验 parent。非空状态指针还要满足 int 对齐及实际可写条件。关本地中断后查找
 * PROC_ZOMBIE，找到就复制退出码、摘除 PID 与进程链节点，再释放该子进程的内核栈与 PCB。
 * 无匹配子进程返回 -E_BAD_PROC；有子进程但暂未退出时，设置 SLEEPING 和 WT_CHILD，
 * 调用 schedule。重新被调度后循环重查，避免把“收到唤醒”当作“已经有符合条件的僵尸”。
 * 退出通知与睡眠登记受同一单核关中断约束，避免错过唤醒。被 kill 打断时走当前进程退出路径。
 */
int do_wait(int pid, int *code_store)
{
    if (code_store != NULL &&
        ((uintptr_t)code_store % __alignof__(*code_store) != 0 ||
         !mapped_buffer(current->mm, (uintptr_t)code_store, sizeof(*code_store), 1)))
        return -E_INVAL;
    bool intr_flag;
    local_intr_save(intr_flag);
    for (;;) {
        struct proc_struct *child = pid == 0 ? current->cptr : find_proc(pid);
        if (child == NULL || child->parent != current) {
            local_intr_restore(intr_flag);
            return -E_BAD_PROC;
        }
        while (child != NULL && child->state != PROC_ZOMBIE)
            child = pid == 0 ? child->optr : NULL;
        if (child != NULL) {
            if (code_store != NULL) {
#ifdef LAB5_COW
                struct mm_struct *mm = current->mm;
                if (mm != NULL) {
                    uintptr_t addr = (uintptr_t)code_store;
                    for (uintptr_t page = ROUNDDOWN(addr, PGSIZE);
                         page < addr + sizeof(*code_store); page += PGSIZE) {
                        pte_t *pte = get_pte(mm->pgdir, page, 0);
                        /*
                         * COW 下 wait 的退出码写回是内核发起的写操作。查询通过后，仍要把实际将写入的页
                         * 变成该地址空间的可写页。若 resolve_cow 失败，当前僵尸尚未摘除，父进程可用其他
                         * 有效状态指针重试。页分离成功后才写 exit_code，并完成回收。
                         */
                        if (*pte & PTE_COW) {
                            int ret = resolve_cow(mm, page);
                            if (ret != 0) {
                                local_intr_restore(intr_flag);
                                return ret;
                            }
                        }
                    }
                }
#endif
                *code_store = child->exit_code;
            }
            unhash_proc(child);
            remove_links(child);
            local_intr_restore(intr_flag);
            put_kstack(child);
            kfree(child);
            return 0;
        }
        current->state = PROC_SLEEPING;
        current->wait_state = WT_CHILD;
        schedule();
        if (current->flags & PF_EXITING)
            do_exit(-E_KILLED);
    }
}


//lab5 function3 2411804 2411738 2412592
/*
 * 【补写：同一返回点如何得到两个 fork 返回值】子帧放在新内核栈顶部，复制父帧时父的
 * EPC 已在 CAUSE_USER_ECALL 分支前移。对子帧把 a0 写零，父帧则由系统调用分发器写入子 PID。
 * 默认情况下用户子进程保留父的虚拟 sp，父子各自的映射决定它们看到的栈页。S 态新线程
 * 初始 sp 落在保留帧下方，避免 C 函数调用覆盖该帧。context 指向 forkret 与新内核栈，
 * 让调度器以普通切换接口启动一个从未运行过的进程。
 */
static void
copy_thread(struct proc_struct *proc, uintptr_t stack, struct trapframe *tf)
{
    uintptr_t top = proc->kstack + KSTACKSIZE;
    proc->tf = (struct trapframe *)top - 1;
    *proc->tf = *tf;
    proc->tf->gpr.a0 = 0;
    // The initial supervisor stack must leave the saved trapframe intact.
    proc->tf->gpr.sp = stack != 0 ? stack : ((tf->status & SSTATUS_SPP) ? (uintptr_t)proc->tf : tf->gpr.sp);
    proc->context.ra = (uintptr_t)forkret;
    proc->context.sp = (uintptr_t)proc->tf;
}

/*
 * 【补写：创建与发布分离】先检查数量上限，再依次取得 PCB、独立内核栈、mm 和初始执行现场。
 * 任一步失败只回收已经取得的资源。全部成功后关本地中断，依次分 PID、入哈希、挂全局和父子链，
 * 最后 wakeup_proc 将其设为 RUNNABLE。此时调度器才能看到完整的新进程。返回值为子 PID；
 * 真正何时运行由 schedule 决定。用 forktest 可观察批量创建、不同子 PID 与等待回收之间的关系。
 */
int
do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf)
{
    if (nr_process >= MAX_PROCESS)
        return -E_NO_FREE_PROC;

    struct proc_struct *proc = alloc_proc();
    if (proc == NULL)
        return -E_NO_MEM;

    proc->parent = current;
    int ret = setup_kstack(proc);
    if (ret != 0)
        goto free_proc;

    ret = copy_mm(clone_flags, proc);
    if (ret != 0)
        goto free_stack;
    copy_thread(proc, stack, tf);

    bool intr_flag;
    local_intr_save(intr_flag);
    proc->pid = get_pid();
    hash_proc(proc);
    set_links(proc);
    wakeup_proc(proc);
    local_intr_restore(intr_flag);
    return proc->pid;

free_stack:
    put_kstack(proc);
free_proc:
    kfree(proc);
    return ret;
}


//lab5 function4 2411804 2411738 2412592
/*
 * 【手册模块四：退出的两个阶段】运行中的进程先切回公共页表再释放自己的 mm，
 * 保留 PCB、PID 和正在使用的内核栈。在关中断区间记退出码并转为 ZOMBIE；父若等子，
 * 通知 wakeup_proc。仍存活的或已退出的子进程都移交 init，并修正兄弟链，保证最终有主体回收。
 * 退出者调用 schedule 离开当前栈，后续由另一个进程在 do_wait 回收。禁止 idle/init 退出，
 * 因为它们承担无任务时的落点和孤儿收养职责。预期僵尸不会再被选中，若重新运行触发 panic。
 */
int do_exit(int error_code)
{
    assert(current != idleproc && current != initproc);
    struct mm_struct *mm = current->mm;
    if (mm != NULL) {
        current->mm = NULL;
        current->pgdir = boot_pgdir_pa;
        lsatp(boot_pgdir_pa);
        flush_tlb();
        drop_mm(mm);
    }
    bool intr_flag;
    local_intr_save(intr_flag);
    current->exit_code = error_code;
    current->state = PROC_ZOMBIE;
    struct proc_struct *parent = current->parent;
    if (parent->wait_state == WT_CHILD)
        wakeup_proc(parent);

    while (current->cptr != NULL) {
        struct proc_struct *child = current->cptr;
        current->cptr = child->optr;
        if (current->cptr != NULL)
            current->cptr->yptr = NULL;
        child->parent = initproc;
        child->yptr = NULL;
        child->optr = initproc->cptr;
        if (child->optr != NULL)
            child->optr->yptr = child;
        initproc->cptr = child;
        if (child->state == PROC_ZOMBIE && initproc->wait_state == WT_CHILD)
            wakeup_proc(initproc);
    }

    schedule();
    local_intr_restore(intr_flag);
    panic("zombie process resumed");
}

/*
 * 【补写：主动请求重新调度】只置 need_resched，并按 ABI 返回 0。
 * 用户调用的实际切换由 trap 尾部执行；同一个尾部也处理时钟中断设置的重调度标记。
 * 主动让出后如果当前仍是唯一可运行任务，调度器可以再次选中它。
 */
int do_yield(void)
{
    current->need_resched = 1;
    return 0;
}

/*
 * 【补写：延迟生效的终止】查找 PID 后写 PF_EXITING。若目标在 WT_INTERRUPTED 类的
 * 等待中，wakeup_proc 路径使它恢复到可运行状态，再在 do_wait 或用户 trap 返回的安全位置退出。
 * 已经处于僵尸状态的进程只等回收。init 不接收普通终止请求。此教学接口只提供退出标志和
 * 等待唤醒，未实现 POSIX 信号队列、信号屏蔽与信号处理器。
 */
int do_kill(int pid)
{
    bool intr_flag;
    local_intr_save(intr_flag);
    struct proc_struct *proc = find_proc(pid);
    int ret = -E_INVAL;
    if (proc != NULL && proc != initproc && proc->state != PROC_ZOMBIE) {
        if (proc->flags & PF_EXITING) {
            ret = -E_KILLED;
        } else {
            proc->flags |= PF_EXITING;
            if (proc->wait_state & WT_INTERRUPTED)
                wakeup_proc(proc);
            ret = 0;
        }
    }
    local_intr_restore(intr_flag);
    return ret;
}


/*
 * 【框架：嵌入 ELF 的符号】内核链接器以二进制输入读取 obj/__user_*.out 时生成
 * _binary_*_start 与 _binary_*_size 等符号。start 指向被嵌入的文件字节；size 是绝对符号，
 * 通过符号值取得长度。KERNEL_EXECVE 用标识符拼接选择文件，KERNEL_EXECVE2 接收 Makefile
 * 展开出的选定样例符号。实际装载仍由 do_execve/load_icode 完成。
 */
#define __KERNEL_EXECVE(name, binary, size) ({           \
    cprintf("kernel_execve: pid = %d, name = \"%s\".\n", \
            current->pid, name);                         \
    kernel_execve(name, binary, (size_t)(size));         \
})

#define KERNEL_EXECVE(x) ({                                    \
    extern unsigned char _binary_obj___user_##x##_out_start[], \
        _binary_obj___user_##x##_out_size[];                   \
    __KERNEL_EXECVE(#x, _binary_obj___user_##x##_out_start,    \
                    _binary_obj___user_##x##_out_size);        \
})

#define __KERNEL_EXECVE2(x, xstart, xsize) ({   \
    extern unsigned char xstart[], xsize[];     \
    __KERNEL_EXECVE(#x, xstart, (size_t)xsize); \
})

#define KERNEL_EXECVE2(x, xstart, xsize) __KERNEL_EXECVE2(x, xstart, xsize)


//lab5 function2 2411804 2411738 2412592




/*
 * 【补写：第一条用户指令的跳板】调用 exec 之前关本地中断，以免构造首次返回现场期间
 * 发生非预期切换。这里由内核线程直接调用 do_execve，使用事先保留的 trapframe；成功后
 * forkrets 切换到它并经 sret 直接进入 U 态。失败才走正常 C 返回和中断状态恢复。
 * 后续从用户态发起的 exec 则复用当前 syscall 捕获的真实陷阱帧。
 */
static int kernel_execve(const char *name, unsigned char *binary, size_t size)
{
    bool intr_flag;
    local_intr_save(intr_flag);
    int ret = do_execve(name, strlen(name), binary, size);
    if (ret == 0)
        forkrets(current->tf);
    local_intr_restore(intr_flag);
    return ret;
}

/*
 * 【补写：选择内嵌用户程序】普通构建启动 exit 样例，评分或 build-样例名
 * 设置 TEST、TESTSTART、TESTSIZE 后选择同一内核镜像中的另一个嵌入 ELF。过渡进程
 * 沿用自己的 PID 和调度身份，成功 exec 后开始执行该 ELF 的 _start。
 */
static int user_main(void *arg)
{
#ifdef TEST
    return KERNEL_EXECVE2(TEST, TESTSTART, TESTSIZE);
#else
    return KERNEL_EXECVE(exit);
#endif
}

/*
 * 【补写：启动用户链与验收】init 创建过渡内核线程，以 pid=0 循环等待任一子进程，
 * 直到子进程列表清空。此时应仅剩 idle 与 init，空闲页数应恢复到启动用户链前的基线。
 * 这项检查能定位 fork、exit、wait 或页表释放中的泄漏。评分模式随后停到供 GDB
 * 使用的 readline 观察点；通常运行时 init 睡眠，系统回到 idle 并继续响应时钟中断。
 */
static int init_main(void *arg)
{
    size_t pages = nr_free_pages();
    assert(kernel_thread(user_main, NULL, 0) > 0);
    while (do_wait(0, NULL) == 0)
        schedule();
    assert(current->cptr == NULL && nr_process == 2);
    cprintf("all user-mode processes have quit.\n");
    assert(nr_free_pages() == pages);
    cprintf("init check memory pass.\n");
#ifdef DEBUG_GRADE
    readline(NULL);
#endif
    current->state = PROC_SLEEPING;
    schedule();
    panic("init thread resumed");
}

/*
 * 【补写：两级启动】先初始化进程链和 PID 哈希桶，建立 pid=0 的 idle PCB。
 * idle 复用 bootstack 并设 need_resched，使 cpu_idle 尽快调度。将 current 指向 idle 后，
 * kernel_thread 才能把 idle 设为 init 的父进程。init 以普通可运行进程的方式被发布；
 * 之后 init_main 创建 pid=2 的过渡线程，再装入首个用户程序。
 */
void
proc_init(void)
{
    list_init(&proc_list);
    for (size_t i = 0; i < HASH_LIST_SIZE; i++)
        list_init(&hash_list[i]);

    idleproc = alloc_proc();
    assert(idleproc != NULL);
    idleproc->pid = 0;
    idleproc->state = PROC_RUNNABLE;
    idleproc->kstack = (uintptr_t)bootstack;
    idleproc->need_resched = 1;
    set_proc_name(idleproc, "idle");
    nr_process++;
    current = idleproc;

    int pid = kernel_thread(init_main, NULL, 0);
    assert(pid > 0);
    initproc = find_proc(pid);
    assert(initproc != NULL);
    set_proc_name(initproc, "init");
}


//LAB4 function3 2411804 2411738 2412592
/*
 * 【继承 Lab 4：切换当前进程】prev 保存旧 PCB，current 先指向目标。只有物理根页表基址
 * 不同才写 satp 并全局刷新当前 hart 的 TLB，避免旧地址空间的缓存命中。两个地址空间共享
 * 高地址内核映射，所以写 satp 后仍能在同一内核代码和内核栈语境下进入 switch_to。
 * switch_to 只保存内核执行所需的 ABI 寄存器。一个进程从自己的保存点回来时，才恢复当初保存
 * 的中断状态。用户的完整寄存器由 trapframe 另外管理。
 */
void
proc_run(struct proc_struct *proc)
{
    if (proc == current)
        return;

    bool intr_flag;
    local_intr_save(intr_flag);
    struct proc_struct *prev = current;
    current = proc;
    if (prev->pgdir != proc->pgdir)
    {
        uintptr_t satp = ((uintptr_t)SATP_MODE_SV39 << 60)
                         | (proc->pgdir >> RISCV_PGSHIFT);
        write_csr(satp, satp);
        flush_tlb();
    }
    switch_to(&prev->context, &proc->context);
    local_intr_restore(intr_flag);
}

void
cpu_idle(void)
{
    while (1)
    {
        if (current->need_resched)
            schedule();
    }
}
