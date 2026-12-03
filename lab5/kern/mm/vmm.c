#include <vmm.h>
#include <sync.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
#include <error.h>
#include <pmm.h>
#include <riscv.h>
#include <kmalloc.h>

/*
  vmm design include two parts: mm_struct (mm) & vma_struct (vma)
  mm is the memory manager for the set of continuous virtual memory
  area which have the same PDT. vma is a continuous virtual memory area.
  There a linear link list for vma & a redblack link list for vma in mm.
---------------
  mm related functions:
   golbal functions
     struct mm_struct * mm_create(void)
     void mm_destroy(struct mm_struct *mm)
     int do_pgfault(struct mm_struct *mm, uint32_t error_code, uintptr_t addr)
--------------
  vma related functions:
   global functions
     struct vma_struct * vma_create (uintptr_t vm_start, uintptr_t vm_end,...)
     void insert_vma_struct(struct mm_struct *mm, struct vma_struct *vma)
     struct vma_struct * find_vma(struct mm_struct *mm, uintptr_t addr)
   local functions
     inline void check_vma_overlap(struct vma_struct *prev, struct vma_struct *next)
---------------
   check correctness functions
     void check_vmm(void);
     void check_vma_struct(void);
     void check_pgfault(void);
*/

static void check_vmm(void);
static void check_vma_struct(void);

// mm_create -  alloc a mm_struct & initialize it.
/*
 * 【框架：创建地址空间描述符】mmap_list 管 VMA，mmap_cache 保存最近命中的区间，
 * pgdir 根表由调用方建立，map_count 记录区间数。初始 mm_count=0，只在 PCB 真正引用时
 * 增加。mm_lock 用于地址空间操作的临界区。VMA 是区域和权限的记录，页表是硬件实际访问的
 * 映射，两套状态在按需分配、权限校验和释放时互相配合。
 */
struct mm_struct *
mm_create(void)
{
    struct mm_struct *mm = kmalloc(sizeof(struct mm_struct));

    if (mm != NULL)
    {
        list_init(&(mm->mmap_list));
        mm->mmap_cache = NULL;
        mm->pgdir = NULL;
        mm->map_count = 0;

        mm->sm_priv = NULL;

        set_mm_count(mm, 0);
        lock_init(&(mm->mm_lock));
    }
    return mm;
}

// vma_create - alloc a vma_struct & initialize it. (addr range: vm_start~vm_end)
struct vma_struct *
vma_create(uintptr_t vm_start, uintptr_t vm_end, uint32_t vm_flags)
{
    struct vma_struct *vma = kmalloc(sizeof(struct vma_struct));

    if (vma != NULL)
    {
        vma->vm_start = vm_start;
        vma->vm_end = vm_end;
        vma->vm_flags = vm_flags;
    }
    return vma;
}

// find_vma - find a vma  (vma->vm_start <= addr <= vma_vm_end)
/*
 * 【框架：用半开区间判断归属】当前实现查找覆盖 addr 的区间，命中条件是 vm_start <= addr
 * 且 addr < vm_end。先查最近命中的缓存，再扫链表，落入两段之间的空洞返回空。
 * VMA 命中只说明访问可能合法，实际页此刻可能还未分配，或者受 COW 硬件权限保护。
 */
struct vma_struct *
find_vma(struct mm_struct *mm, uintptr_t addr)
{
    struct vma_struct *vma = NULL;
    if (mm != NULL)
    {
        vma = mm->mmap_cache;
        if (!(vma != NULL && vma->vm_start <= addr && vma->vm_end > addr))
        {
            bool found = 0;
            list_entry_t *list = &(mm->mmap_list), *le = list;
            while ((le = list_next(le)) != list)
            {
                vma = le2vma(le, list_link);
                if (vma->vm_start <= addr && addr < vma->vm_end)
                {
                    found = 1;
                    break;
                }
            }
            if (!found)
            {
                vma = NULL;
            }
        }
        if (vma != NULL)
        {
            mm->mmap_cache = vma;
        }
    }
    return vma;
}

// check_vma_overlap - check if vma1 overlaps vma2 ?
static inline void
check_vma_overlap(struct vma_struct *prev, struct vma_struct *next)
{
    assert(prev->vm_start < prev->vm_end);
    assert(prev->vm_end <= next->vm_start);
    assert(next->vm_start < next->vm_end);
}

// insert_vma_struct -insert vma in mm's list link
/*
 * 【框架：维持有序且不重叠的 VMA】按 vm_start 寻找前驱与后继；有序不变量成立时，
 * 检查相邻两个边界即可验证插入不会重叠。新区间可以紧邻现有区间。挂链成功后写入拥有者
 * vm_mm 并增加 map_count。复制做独立 VMA 节点，不能把父进程的链表节点直接挂到子链。
 */
void insert_vma_struct(struct mm_struct *mm, struct vma_struct *vma)
{
    assert(vma->vm_start < vma->vm_end);
    list_entry_t *list = &(mm->mmap_list);
    list_entry_t *le_prev = list, *le_next;

    list_entry_t *le = list;
    while ((le = list_next(le)) != list)
    {
        struct vma_struct *mmap_prev = le2vma(le, list_link);
        if (mmap_prev->vm_start > vma->vm_start)
        {
            break;
        }
        le_prev = le;
    }

    le_next = list_next(le_prev);

    /* check overlap */
    if (le_prev != list)
    {
        check_vma_overlap(le2vma(le_prev, list_link), vma);
    }
    if (le_next != list)
    {
        check_vma_overlap(vma, le2vma(le_next, list_link));
    }

    vma->vm_mm = mm;
    list_add_after(le_prev, &(vma->list_link));

    mm->map_count++;
}

// mm_destroy - free mm and mm internal fields
/*
 * 【框架：释放地址空间元数据】要求 mm_count 已为零。逐个摘除并释放 VMA 节点，
 * 最后释放 mm。本函数不替代 exit_mmap 或 put_pgdir，调用者应按先数据映射和下级表、
 * 再根表、最后元数据的顺序处理。
 */
void mm_destroy(struct mm_struct *mm)
{
    assert(mm_count(mm) == 0);

    list_entry_t *list = &(mm->mmap_list), *le;
    while ((le = list_next(list)) != list)
    {
        list_del(le);
        kfree(le2vma(le, list_link)); // kfree vma
    }
    kfree(mm); // kfree mm
    mm = NULL;
}

/*
 * 【框架：登记映射区间】将请求向页粒度扩展并核对用户范围，分配 VMA 并插入列表。
 * 成功的 mm_map 不会立即分配区间内的所有物理页。加载器随后逐页填 ELF 段；
 * 用户栈则由缺页路径按需分配。vma_store 可供调用方取得已插入的描述符。
 */
int mm_map(struct mm_struct *mm, uintptr_t addr, size_t len, uint32_t vm_flags,
           struct vma_struct **vma_store)
{
    uintptr_t start = ROUNDDOWN(addr, PGSIZE), end = ROUNDUP(addr + len, PGSIZE);
    if (!USER_ACCESS(start, end))
    {
        return -E_INVAL;
    }

    assert(mm != NULL);

    int ret = -E_INVAL;

    struct vma_struct *vma;
    if ((vma = find_vma(mm, start)) != NULL && end > vma->vm_start)
    {
        goto out;
    }
    ret = -E_NO_MEM;

    if ((vma = vma_create(start, end, vm_flags)) == NULL)
    {
        goto out;
    }
    insert_vma_struct(mm, vma);
    if (vma_store != NULL)
    {
        *vma_store = vma;
    }
    ret = 0;

out:
    return ret;
}

//lab5 function3 2411804 2411738 2412592
/*
 * 【手册模块三：复制区间和叶页】每个父 VMA 复制起点、终点和权限，先登记到子 mm，
 * 再对该区间调用 copy_range。这样子页表中每条已建用户映射都有 VMA 归属；
 * 遇到部分复制失败时，调用方也能按已登记区间回收已安装映射。父子各持有独立 VMA，
 * COW 时可能共享物理页，但对某一地址空间的映射操作仍通过它自己的页表进行。
 */
int dup_mmap(struct mm_struct *to, struct mm_struct *from)
{
    list_entry_t *head = &from->mmap_list;
    for (list_entry_t *entry = list_next(head); entry != head; entry = list_next(entry)) {
        struct vma_struct *vma = le2vma(entry, list_link);
        struct vma_struct *copy = vma_create(vma->vm_start, vma->vm_end, vma->vm_flags);
        if (copy == NULL)
            return -E_NO_MEM;
        insert_vma_struct(to, copy);
        int ret = copy_range(to->pgdir, from->pgdir, vma->vm_start, vma->vm_end, 0);
        if (ret != 0)
            return ret;
    }
    return 0;
}




#ifdef LAB5_COW
/*
 * 【COW 扩展：处理一个原本允许写入的用户页】先从页地址查 VMA 写权限，再验证
 * 叶项确实存在且有 U/COW 位。这两层验证把原始只读页和暂时失去硬件写权限的 COW 页区分开。
 * page_ref=1 时没有其他页表映射引用该页，直接经 page_insert 恢复写权限；
 * 多个引用时分配新页，复制旧数据，再用可写的私有映射替换旧叶项，
 * 旧物理页引用相应减少。PTE_USER 不含软件 COW 位，恢复的普通可写页不继续带 COW 标记。
 * 返回成功后用户写故障保留原 EPC 并重试；wait 中的写回则等页修复后直接写。
 */
int resolve_cow(struct mm_struct *mm, uintptr_t address)
{
    uintptr_t va = ROUNDDOWN(address, PGSIZE);
    if (!user_mem_check(mm, va, PGSIZE, 1))
        return -E_INVAL;

    pte_t *pte;
    struct Page *old = get_page(mm->pgdir, va, &pte);
    if (old == NULL || (*pte & (PTE_COW | PTE_U)) != (PTE_COW | PTE_U))
        return -E_INVAL;

    uint32_t perm = (*pte & PTE_USER) | PTE_W;
    if (page_ref(old) == 1)
        return page_insert(mm->pgdir, old, va, perm);

    struct Page *page = alloc_page();
    if (page == NULL)
        return -E_NO_MEM;
    memcpy(page2kva(page), page2kva(old), PGSIZE);
    int ret = page_insert(mm->pgdir, page, va, perm);
    if (ret != 0)
        free_page(page);
    return ret;
}
#endif

/*
 * 【框架：两遍释放】第一遍按 VMA 移除所有数据页引用，第二遍检查并释放失去叶项
 * 的页表分支。以覆盖同一页表页的两个 VMA 为例，先完成所有叶项清除，才能准确判断表为空。
 * 此处仍需要完整的 VMA 链作遍历范围，因此 mm_destroy 必须放在后面。
 */
void exit_mmap(struct mm_struct *mm)
{
    assert(mm != NULL && mm_count(mm) == 0);
    pde_t *pgdir = mm->pgdir;
    list_entry_t *list = &(mm->mmap_list), *le = list;
    while ((le = list_next(le)) != list)
    {
        struct vma_struct *vma = le2vma(le, list_link);
        unmap_range(pgdir, vma->vm_start, vma->vm_end);
    }
    while ((le = list_next(le)) != list)
    {
        struct vma_struct *vma = le2vma(le, list_link);
        exit_range(pgdir, vma->vm_start, vma->vm_end);
    }
}

/*
 * 【框架接口：地址区间校验后拷贝】writable 决定是否额外要求源区间可写。
 * 这里通过 user_mem_check 做 VMA 权限检查。实验补写的 exec/wait 还需要 mapped_buffer
 * 确认当前有效 PTE，并在 COW 写回时处理私有化；只用这一层基础检查不能覆盖所有路径条件。
 */
bool copy_from_user(struct mm_struct *mm, void *dst, const void *src, size_t len, bool writable)
{
    if (!user_mem_check(mm, (uintptr_t)src, len, writable))
    {
        return 0;
    }
    memcpy(dst, src, len);
    return 1;
}

bool copy_to_user(struct mm_struct *mm, void *dst, const void *src, size_t len)
{
    if (!user_mem_check(mm, (uintptr_t)dst, len, 1))
    {
        return 0;
    }
    memcpy(dst, src, len);
    return 1;
}

// vmm_init - initialize virtual memory management
//          - now just call check_vmm to check correctness of vmm
void vmm_init(void)
{
    check_vmm();
}

// check_vmm - check correctness of vmm
static void
check_vmm(void)
{
    // size_t nr_free_pages_store = nr_free_pages();

    check_vma_struct();
    // check_pgfault();

    cprintf("check_vmm() succeeded.\n");
}

static void
check_vma_struct(void)
{
    // size_t nr_free_pages_store = nr_free_pages();

    struct mm_struct *mm = mm_create();
    assert(mm != NULL);

    int step1 = 10, step2 = step1 * 10;

    int i;
    for (i = step1; i >= 1; i--)
    {
        struct vma_struct *vma = vma_create(i * 5, i * 5 + 2, 0);
        assert(vma != NULL);
        insert_vma_struct(mm, vma);
    }

    for (i = step1 + 1; i <= step2; i++)
    {
        struct vma_struct *vma = vma_create(i * 5, i * 5 + 2, 0);
        assert(vma != NULL);
        insert_vma_struct(mm, vma);
    }

    list_entry_t *le = list_next(&(mm->mmap_list));

    for (i = 1; i <= step2; i++)
    {
        assert(le != &(mm->mmap_list));
        struct vma_struct *mmap = le2vma(le, list_link);
        assert(mmap->vm_start == i * 5 && mmap->vm_end == i * 5 + 2);
        le = list_next(le);
    }

    for (i = 5; i <= 5 * step2; i += 5)
    {
        struct vma_struct *vma1 = find_vma(mm, i);
        assert(vma1 != NULL);
        struct vma_struct *vma2 = find_vma(mm, i + 1);
        assert(vma2 != NULL);
        struct vma_struct *vma3 = find_vma(mm, i + 2);
        assert(vma3 == NULL);
        struct vma_struct *vma4 = find_vma(mm, i + 3);
        assert(vma4 == NULL);
        struct vma_struct *vma5 = find_vma(mm, i + 4);
        assert(vma5 == NULL);

        assert(vma1->vm_start == i && vma1->vm_end == i + 2);
        assert(vma2->vm_start == i && vma2->vm_end == i + 2);
    }

    for (i = 4; i >= 0; i--)
    {
        struct vma_struct *vma_below_5 = find_vma(mm, i);
        if (vma_below_5 != NULL)
        {
            cprintf("vma_below_5: i %x, start %x, end %x\n", i, vma_below_5->vm_start, vma_below_5->vm_end);
        }
        assert(vma_below_5 == NULL);
    }

    mm_destroy(mm);

    cprintf("check_vma_struct() succeeded!\n");
}
/*
 * 【框架：逐区间检查】对用户缓冲区检查 [addr, addr+len) 整段属于用户范围，
 * 每次定位覆盖当前地址的 VMA 并校验 R 或 W，然后跳到该 VMA 的末端，继续检查后续部分。
 * 中间有空洞或权限不足都会失败。对于写访问，用户栈的低端第一页作为保护页。
 * 若 mm 为空，调用来源是内核地址空间，校验使用 KERN_ACCESS。此函数不逐项检查 PTE，
 * 所以按需页仍未建立时不要据此直接断定硬件访问会成功。
 */
bool user_mem_check(struct mm_struct *mm, uintptr_t addr, size_t len, bool write)
{
    if (mm != NULL)
    {
        if (!USER_ACCESS(addr, addr + len))
        {
            return 0;
        }
        struct vma_struct *vma;
        uintptr_t start = addr, end = addr + len;
        while (start < end)
        {
            if ((vma = find_vma(mm, start)) == NULL || start < vma->vm_start)
            {
                return 0;
            }
            if (!(vma->vm_flags & ((write) ? VM_WRITE : VM_READ)))
            {
                return 0;
            }
            if (write && (vma->vm_flags & VM_STACK))
            {
                if (start < vma->vm_start + PGSIZE)
                { // check stack start & size
                    return 0;
                }
            }
            start = vma->vm_end;
        }
        return 1;
    }
    return KERN_ACCESS(addr, addr + len);
}