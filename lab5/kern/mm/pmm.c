#include <default_pmm.h>
#include <defs.h>
#include <error.h>
#include <kmalloc.h>
#include <memlayout.h>
#include <mmu.h>
#include <pmm.h>
#include <sbi.h>
#include <dtb.h>
#include <stdio.h>
#include <string.h>
#include <sync.h>
#include <vmm.h>
#include <riscv.h>

// virtual address of physical page array
struct Page *pages;
// amount of physical memory (in pages)
size_t npage = 0;
// The kernel image is mapped at VA=KERNBASE and PA=info.base
uint_t va_pa_offset;
// memory starts at 0x80000000 in RISC-V
const size_t nbase = DRAM_BASE / PGSIZE;

// virtual address of boot-time page directory
pde_t *boot_pgdir_va = NULL;
// physical address of boot-time page directory
uintptr_t boot_pgdir_pa;

// physical memory management
const struct pmm_manager *pmm_manager;

static void enable_paging(void)
{
    write_csr(satp, 0x8000000000000000 | (boot_pgdir_pa >> RISCV_PGSHIFT));
}

static void check_alloc_page(void);
static void check_pgdir(void);
static void check_boot_pgdir(void);

// init_pmm_manager - initialize a pmm_manager instance
/*
 * 【继承 Lab 2：物理页分配策略】pmm_manager 是函数表，当前绑定 default_pmm_manager，
 * 名称会打印到串口。PMM 封装为上层提供按页分配、归还和空闲计数，对链表更新关本地中断；
 * 分配策略在 default_pmm.c，实现可以独立于 fork、ELF 与 VMA 逻辑验证。
 */
static void init_pmm_manager(void)
{
    pmm_manager = &default_pmm_manager;
    cprintf("memory management: %s\n", pmm_manager->name);
    pmm_manager->init();
}

// init_memmap - call pmm->init_memmap to build Page struct for free memory
static void init_memmap(struct Page *base, size_t n)
{
    pmm_manager->init_memmap(base, n);
}

// alloc_pages - call pmm->alloc_pages to allocate a continuous n*PAGESIZE
// memory
struct Page *alloc_pages(size_t n)
{
    struct Page *page = NULL;
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        page = pmm_manager->alloc_pages(n);
    }
    local_intr_restore(intr_flag);
    return page;
}

// free_pages - call pmm->free_pages to free a continuous n*PAGESIZE memory
void free_pages(struct Page *base, size_t n)
{
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        pmm_manager->free_pages(base, n);
    }
    local_intr_restore(intr_flag);
}

// nr_free_pages - call pmm->nr_free_pages to get the size (nr*PAGESIZE)
// of current free memory
size_t nr_free_pages(void)
{
    size_t ret;
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        ret = pmm_manager->nr_free_pages();
    }
    local_intr_restore(intr_flag);
    return ret;
}

//lab2 请补充你在lab2中的代码
/*
 * 【继承 Lab 2：用设备树发现物理内存】DTB 解析给出 DRAM 起点和大小。先检查区间、
 * 溢出及内核可管理的上限，再把 end 之后的一段对齐内存用作 Page 描述符数组。
 * npage 在本实现记录的是末端物理页号，描述符索引另要减 nbase。初始化时先设保留，
 * 只有内核映像、页描述符和对齐空隙之后可安全使用的一段加入空闲链表。
 * Page 描述符记录一个物理页的属性，描述符本身与该物理页内容驻留在不同地址。
 */
static void page_init(void) {
    extern char end[];
    uint64_t mem_base = get_memory_base();
    uint64_t mem_size = get_memory_size();
    uint64_t mem_end;
    uintptr_t managed_end, pages_pa, free_begin;
    size_t page_count, descriptor_bytes;

    va_pa_offset = PHYSICAL_MEMORY_OFFSET;
    /* Reject missing DTB data and overflow before using the range. */
    if (mem_base == 0 || mem_size == 0 ||
        mem_size > ~(uint64_t)0 - mem_base) {
        panic("page_init: invalid physical memory range");
    }
    mem_end = mem_base + mem_size;
    if (mem_base > DRAM_BASE || mem_end <= (KERNBASE - PHYSICAL_MEMORY_OFFSET)) {
        panic("page_init: memory does not cover the kernel DRAM base");
    }
    cprintf("physical memory map:\n");
    cprintf("  memory: 0x%016lx, [0x%016lx, 0x%016lx].\n",
            mem_size, mem_base, mem_end - 1);

    managed_end = mem_end < (KERNTOP - PHYSICAL_MEMORY_OFFSET) ?
                  mem_end : (KERNTOP - PHYSICAL_MEMORY_OFFSET);
    managed_end = ROUNDDOWN(managed_end, PGSIZE);
    npage = PPN(managed_end);  /* Absolute end PPN, not the count of DRAM pages. */
    if (npage <= nbase) {
        panic("page_init: no manageable physical pages");
    }
    page_count = npage - nbase;
    descriptor_bytes = page_count * sizeof(struct Page);
    pages_pa = PADDR(end);
    if (pages_pa < (KERNBASE - PHYSICAL_MEMORY_OFFSET) || pages_pa > managed_end ||
        managed_end - pages_pa < PGSIZE - 1) {
        panic("page_init: kernel leaves no room for page descriptors");
    }
    pages_pa = ROUNDUP(pages_pa, PGSIZE);
    if (descriptor_bytes > managed_end - pages_pa) {
        panic("page_init: page descriptors exceed physical memory");
    }
    pages = (struct Page *)(pages_pa + va_pa_offset);
    for (size_t i = 0; i < page_count; i++) {
        pages[i].flags = 0;
        SetPageReserved(&pages[i]);
        set_page_ref(&pages[i], 0);
        pages[i].property = 0;
        list_init(&pages[i].page_link);
    }

    free_begin = ROUNDUP(pages_pa + descriptor_bytes, PGSIZE);
    if (free_begin < managed_end) {
        init_memmap(pa2page(free_begin),
                    (managed_end - free_begin) / PGSIZE);
    }
}


// boot_map_segment - setup&enable the paging mechanism
// parameters
//  la:   linear address of this memory need to map (after x86 segment map)
//  size: memory size
//  pa:   physical address of this memory
//  perm: permission of this memory
/*
 * 【框架：建立内核直映段】la 与 pa 的页内偏移必须一致。将起始地址向下对齐，
 * 将长度按覆盖到的页向上取整，然后分配中间表并安装叶项。启动时先使用汇编的大页过渡映射，
 * pmm_init 再建立带细粒度权限的正式映射。被映射的是现有物理地址，所以这里不同于为
 * 用户分配新数据页的 pgdir_alloc_page。
 */
static void boot_map_segment(pde_t *pgdir, uintptr_t la, size_t size,
                             uintptr_t pa, uint32_t perm)
{
    assert(PGOFF(la) == PGOFF(pa));
    size_t n = ROUNDUP(size + PGOFF(la), PGSIZE) / PGSIZE;
    la = ROUNDDOWN(la, PGSIZE);
    pa = ROUNDDOWN(pa, PGSIZE);
    for (; n > 0; n--, la += PGSIZE, pa += PGSIZE)
    {
        pte_t *ptep = get_pte(pgdir, la, 1);
        assert(ptep != NULL);
        *ptep = pte_create(pa >> PGSHIFT, PTE_V | perm);
    }
}

// boot_alloc_page - allocate one page using pmm->alloc_pages(1)
// return value: the kernel virtual address of this allocated page
// note: this function is used to get the memory for PDT(Page Directory
// Table)&PT(Page Table)
static void *boot_alloc_page(void)
{
    struct Page *p = alloc_page();
    if (p == NULL)
    {
        panic("boot_alloc_page failed.\n");
    }
    return page2kva(p);
}

// pmm_init - setup a pmm to manage physical memory, build PDT&PT to setup
// paging mechanism
//         - check the correctness of pmm & paging mechanism, print PDT&PT
/*
 * 【Lab 2/4 与 Lab 5 的衔接】初始化空闲页后先做分配器自检。正式页表按链接器给出的
 * kernel_rodata 和 kernel_data 边界把内核 text 映为 RX、rodata 映为 R、data 及
 * 可管理的后续物理内存映为 RW。写入 satp 并刷新 TLB 后再检查页表。这样 get_pte
 * 看到的是它能按三级普通页表遍历的结构。最后启动小对象分配器，供 PCB、mm 和 VMA 使用。
 */
void pmm_init(void)
{
    // We need to alloc/free the physical memory (granularity is 4KB or other
    // size).
    // So a framework of physical memory manager (struct pmm_manager)is defined
    // in pmm.h
    // First we should init a physical memory manager(pmm) based on the
    // framework.
    // Then pmm can alloc/free the physical memory.
    // Now the first_fit/best_fit/worst_fit/buddy_system pmm are available.
    init_pmm_manager();

    // detect physical memory space, reserve already used memory,
    // then use pmm->init_memmap to create free page list
    page_init();

    // use pmm->check to verify the correctness of the alloc/free function in a
    // pmm
    check_alloc_page();
    // create boot_pgdir, an initial page directory(Page Directory Table, PDT)
    extern char boot_page_table_sv39[];
    boot_pgdir_va = (pte_t *)boot_page_table_sv39;
    boot_pgdir_pa = PADDR(boot_pgdir_va);

    boot_pgdir_va = boot_alloc_page();
    memset(boot_pgdir_va, 0, PGSIZE);
    extern char kernel_rodata[], kernel_data[];
    uintptr_t text_end = (uintptr_t)kernel_rodata;
    uintptr_t data_start = (uintptr_t)kernel_data;
    boot_map_segment(boot_pgdir_va, KERNBASE, text_end - KERNBASE,
                     PADDR(KERNBASE), PTE_R | PTE_X);
    boot_map_segment(boot_pgdir_va, text_end, data_start - text_end,
                     PADDR(text_end), PTE_R);
    boot_map_segment(boot_pgdir_va, data_start,
                     npage * PGSIZE - PADDR(data_start), PADDR(data_start),
                     PTE_R | PTE_W);
    boot_pgdir_pa = PADDR(boot_pgdir_va);
    enable_paging();
    flush_tlb();

    check_pgdir();

    static_assert(KERNBASE % PTSIZE == 0 && KERNTOP % PTSIZE == 0);

    // now the basic virtual memory map(see memalyout.h) is established.
    // check the correctness of the basic virtual memory map.
    check_boot_pgdir();

    kmalloc_init();
}

// get_pte - get pte and return the kernel virtual address of this pte for la
//        - if the PT contians this pte didn't exist, alloc a page for PT
// parameter:
//  pgdir:  the kernel virtual base address of PDT
//  la:     the linear address need to map
//  create: a logical value to decide if alloc a page for PT
// return vaule: the kernel virtual address of this pte
/*
 * 【框架：从 VA 查找或建立 4 KiB 叶项】Sv39 用 VPN[2]、VPN[1]、VPN[0] 依次索引，
 * 本项目将它们命名为 PDX1、PDX0、PTX。前两级的非叶项用 PPN 指向下级表；通过 KADDR
 * 把保存的物理地址转换成可访问的内核直映指针。create=0 表示查询，缺下级表时直接返回空；
 * create=1 则分配并清零新的表页。此函数返回 PTE 槽的指针，槽可能尚无有效映射；
 * 要查询正在映射的数据页再用 get_page。此处遍历约定服务于正式的普通页映射。
 */
pte_t *get_pte(pde_t *pgdir, uintptr_t la, bool create)
{
    pde_t *pdep1 = &pgdir[PDX1(la)];
    if (!(*pdep1 & PTE_V))
    {
        struct Page *page;
        if (!create || (page = alloc_page()) == NULL)
        {
            return NULL;
        }
        set_page_ref(page, 1);
        uintptr_t pa = page2pa(page);
        memset(KADDR(pa), 0, PGSIZE);
        *pdep1 = pte_create(page2ppn(page), PTE_U | PTE_V);
    }

    pde_t *pdep0 = &((pde_t *)KADDR(PDE_ADDR(*pdep1)))[PDX0(la)];
    if (!(*pdep0 & PTE_V))
    {
        struct Page *page;
        if (!create || (page = alloc_page()) == NULL)
        {
            return NULL;
        }
        set_page_ref(page, 1);
        uintptr_t pa = page2pa(page);
        memset(KADDR(pa), 0, PGSIZE);
        *pdep0 = pte_create(page2ppn(page), PTE_U | PTE_V);
    }
    return &((pte_t *)KADDR(PDE_ADDR(*pdep0)))[PTX(la)];
}

// get_page - get related Page struct for linear address la using PDT pgdir
/*
 * 【框架：翻译软件页描述符】get_pte 找到的是槽，PTE_V 才代表该槽当前有效。
 * 有效叶项中的 PPN 可转换成 Page 指针；ptep_store 允许调用者同时查看权限或者更新叶项。
 * 读查询传 create=0，因此栈洞、空地址和未建表支路不会被查询隐式分配。
 */
struct Page *get_page(pde_t *pgdir, uintptr_t la, pte_t **ptep_store)
{
    pte_t *ptep = get_pte(pgdir, la, 0);
    if (ptep_store != NULL)
    {
        *ptep_store = ptep;
    }
    if (ptep != NULL && *ptep & PTE_V)
    {
        return pte2page(*ptep);
    }
    return NULL;
}

// page_remove_pte - free an Page sturct which is related linear address la
//                - and clean(invalidate) pte which is related linear address la
// note: PT is changed, so the TLB need to be invalidate
/*
 * 【继承：撤销一条有效映射】从旧 PTE 找到 Page，递减物理页映射引用数，归零时交回 PMM。
 * 清空叶项并失效原 VA 的 TLB 条目，避免 CPU 复用旧翻译。共享页在任意一个进程退出时通常
 * 只减一次引用，仍被其他 PTE 指向时保持有效。下级表页的生命周期由 exit_range 另外处理。
 */
static inline void page_remove_pte(pde_t *pgdir, uintptr_t la, pte_t *ptep)
{
    if (*ptep & PTE_V)
    {
        struct Page *page = pte2page(*ptep);
        page_ref_dec(page);
        if (page_ref(page) == 0)
        {
            free_page(page);
        }
        *ptep = 0;
        tlb_invalidate(pgdir, la);
    }
}

void page_remove(pde_t *pgdir, uintptr_t la)
{
    pte_t *pte = get_pte(pgdir, la, 0);
    if (pte != NULL)
        page_remove_pte(pgdir, la, pte);
}

/*
 * 【框架：页粒度解除映射】只操作用户合法且页对齐的区间，逐页清除叶项。
 * 如果该地址没有建立末级页表，可以跳到下一个 PTSIZE 边界。此处理回收数据页的引用，
 * 而页表页留给 exit_range 检查；VMA 元数据在两个阶段之间仍用于指示释放区间。
 */
void unmap_range(pde_t *pgdir, uintptr_t start, uintptr_t end)
{
    assert(start % PGSIZE == 0 && end % PGSIZE == 0);
    assert(USER_ACCESS(start, end));

    do
    {
        pte_t *ptep = get_pte(pgdir, start, 0);
        if (ptep == NULL)
        {
            start = ROUNDDOWN(start + PTSIZE, PTSIZE);
            continue;
        }
        if (*ptep != 0)
        {
            page_remove_pte(pgdir, start, ptep);
        }
        start += PGSIZE;
    } while (start != 0 && start < end);
}

/*
 * 【框架及补充：释放已清空的用户页表层级】一张末级表覆盖 2 MiB，一个上级分支覆盖 1 GiB。
 * 即使只遍历某个 VMA 的地址范围，决定释放一张表时也必须扫描整张表的有效位。
 * 不同 VMA 可能共享同一张表页，只检查当前区间会误删别的映射。先处理子表并清除父项，
 * 再判断中间目录是否空。根表由 put_pgdir 释放，共享的高地址内核映射位于检查范围之外。
 */
void exit_range(pde_t *pgdir, uintptr_t start, uintptr_t end)
{
    assert(start % PGSIZE == 0 && end % PGSIZE == 0);
    assert(USER_ACCESS(start, end));

    uintptr_t d1start, d0start;
    int free_pt, free_pd0;
    pde_t *pd0, *pt, pde1, pde0;
    d1start = ROUNDDOWN(start, PDSIZE);
    d0start = ROUNDDOWN(start, PTSIZE);
    do
    {
        // level 1 page directory entry
        pde1 = pgdir[PDX1(d1start)];
        // if there is a valid entry, get into level 0
        // and try to free all page tables pointed to by
        // all valid entries in level 0 page directory,
        // then try to free this level 0 page directory
        // and update level 1 entry
        if (pde1 & PTE_V)
        {
            pd0 = page2kva(pde2page(pde1));
            // try to free all page tables
            free_pd0 = 1;
            do
            {
                pde0 = pd0[PDX0(d0start)];
                if (pde0 & PTE_V)
                {
                    pt = page2kva(pde2page(pde0));
                    // try to free page table
                    free_pt = 1;
                    for (int i = 0; i < NPTEENTRY; i++)
                        if (pt[i] & PTE_V)
                        {
                            free_pt = 0;
                            break;
                        }
                    // free it only when all entry are already invalid
                    if (free_pt)
                    {
                        free_page(pde2page(pde0));
                        pd0[PDX0(d0start)] = 0;
                    }
                }

                d0start += PTSIZE;
            } while (d0start != 0 && d0start < d1start + PDSIZE && d0start < end);
            // free level 0 page directory only when all pde0s in it are already invalid
            for (size_t i = 0; i < NPTEENTRY; i++) {
                if (pd0[i] & PTE_V) {
                    free_pd0 = 0;
                    break;
                }
            }
            if (free_pd0)
            {
                free_page(pde2page(pde1));
                pgdir[PDX1(d1start)] = 0;
            }
        }
        d1start += PDSIZE;
        d0start = d1start;
    } while (d1start != 0 && d1start < end);
}


//lab5 function3 2411804 2411738 2412592
/*
 * 【手册模块三：复制实际映射】以页对齐的 VMA 区间为输入，get_page 查父页表。
 * 尚未分配的页留为空，子进程仍可通过复制后的 VMA 在后续缺页处理时获得自己的页面。
 * 普通模式为每个有效页分配新 Page，从内核直映地址复制 4 KiB，按原来的用户权限安装到
 * 相同的虚拟页地址。分配或插入失败会终止本次复制，未挂入页表的临时页在这里释放；
 * 已映射的子页由 copy_mm 走整张地址空间的回滚流程。
 * share 参数描述本辅助函数是否直接共享物理页；普通 fork 此处传 0，CLONE_VM
 * 使用同一根表而无需调用 copy_range。
 */
int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share)
{
    assert(PGOFF(start) == 0 && PGOFF(end) == 0 && USER_ACCESS(start, end));
    for (; start < end; start += PGSIZE) {
        pte_t *pte;
        struct Page *src = get_page(from, start, &pte);
        if (src == NULL)
            continue;
        uint32_t perm = *pte & PTE_USER;
#ifdef LAB5_COW
        /*
         * 【COW 扩展：fork 时建立共享】COW 编译模式下，原先可写或已带 COW 的页，
         * 在子页表装为只读加 COW，page_insert 增加物理页引用数。原本只读的页可以共享，
         * 也保持只读，而且无需加写时复制标志。对子表安装成功后，才撤销父表的写权限并刷新父 VA
         * 的 TLB；只清 PTE 的 W 位而不刷新 TLB 会留下 CPU 缓存的旧写权限。失败回滚时已加入的
         * 子映射被撤销。父页若剩一个引用但仍带 COW，下一次写即可原地恢复 W。
         */
        if (!share) {
            if (*pte & (PTE_W | PTE_COW))
                perm = (perm & ~PTE_W) | PTE_COW;
            int ret = page_insert(to, src, start, perm);
            if (ret != 0)
                return ret;
            if (*pte & PTE_W) {
                *pte = (*pte & ~PTE_W) | PTE_COW;
                tlb_invalidate(from, start);
            }
            continue;
        }
#endif
        struct Page *page = share ? src : alloc_page();
        if (page == NULL)
            return -E_NO_MEM;
        if (!share)
            memcpy(page2kva(page), page2kva(src), PGSIZE);
        int ret = page_insert(to, page, start, perm);
        if (ret != 0) {
            if (!share)
                free_page(page);
            return ret;
        }
    }
    return 0;
}



//lab4 请补充你在lab4中的代码
/*
 * 【复用 Lab 4：安装或替换一个叶项】先确保叶槽存在；若目标已映射到同一 Page，
 * 只更新权限并刷新 TLB，不改变引用数。若换页，撤销旧 PTE 后增加新页引用。
 * 硬件要求本实现的可写叶项同时设置读位，并需要 R 或 X 表示叶项。
 * pte_create 写入物理页号和权限，TLB 失效使新翻译或新权限可见。
 * 对 COW 而言，同页权限更新和跨页替换正好由这个接口处理。
 */
int page_insert(pde_t *pgdir, struct Page *page, uintptr_t la, uint32_t perm)
{
    pte_t *ptep = get_pte(pgdir, la, 1);
    if (ptep == NULL)
        return -E_NO_MEM;

    if (!(*ptep & PTE_V) || pte2page(*ptep) != page)
    {
        page_remove_pte(pgdir, la, ptep);
        page_ref_inc(page);
    }
    if (perm & PTE_W)
        perm |= PTE_R;
    if (!(perm & (PTE_R | PTE_X)))
        perm |= PTE_R;
    *ptep = pte_create(page2ppn(page), PTE_V | perm);
    tlb_invalidate(pgdir, la);
    return 0;
}



// invalidate a TLB entry, but only if the page tables being
// edited are the ones currently in use by the processor.
/*
 * 实际实现直接发出按 VA 的 sfence.vma，pgdir 参数表达调用语义，目前没有据此筛选
 * 当前地址空间。切换根表处另有全局刷新。这个单 hart 教学模型没有跨核 TLB shootdown。
 * 答辩时区分修改内存中的 PTE 与令 CPU 丢弃缓存翻译两步。
 */
void tlb_invalidate(pde_t *pgdir, uintptr_t la)
{
    asm volatile("sfence.vma %0" : : "r"(la));
}

// pgdir_alloc_page - call alloc_page & page_insert functions to
//                  - allocate a page size memory & setup an addr map
//                  - pa<->la with linear address la and the PDT pgdir
/*
 * 【框架：分配加映射】分配新数据页后经 page_insert 安装。如果页表结构无法扩展，
 * 及时归还还没被引用的新页。成功后预期引用数为 1。清零和内容初始化由调用者决定，
 * ELF 装载与按需用户栈都会在把控制权交给用户前清理新页内容。
 */
struct Page *pgdir_alloc_page(pde_t *pgdir, uintptr_t la, uint32_t perm)
{
    struct Page *page = alloc_page();
    if (page != NULL)
    {
        if (page_insert(pgdir, page, la, perm) != 0)
        {
            free_page(page);
            return NULL;
        }
        // swap_map_swappable(check_mm_struct, la, page, 0);
        page->pra_vaddr = la;
        assert(page_ref(page) == 1);
        // cprintf("get No. %d  page: pra_vaddr %x, pra_link.prev %x,
        // pra_link_next %x in pgdir_alloc_page\n", (page-pages),
        // page->pra_vaddr,page->pra_page_link.prev,
        // page->pra_page_link.next);
    }

    return page;
}

static void check_alloc_page(void)
{
    pmm_manager->check();
    cprintf("check_alloc_page() succeeded!\n");
}

/*
 * 【框架自检：用可观测断言验证页表】在启动页表的低地址临时创建映射，检查
 * get_page/get_pte 返回的页、权限以及别名计数，验证同页映射、替换和移除后的页引用。
 * 退出前删除测试表项，并比对空闲页数，防止自检本身留下用户映射或泄漏表页。
 */
static void check_pgdir(void)
{
    // assert(npage <= KMEMSIZE / PGSIZE);
    // The memory starts at 2GB in RISC-V
    // so npage is always larger than KMEMSIZE / PGSIZE
    size_t nr_free_store;

    nr_free_store = nr_free_pages();

    assert(npage <= KERNTOP / PGSIZE);
    assert(boot_pgdir_va != NULL && (uint32_t)PGOFF(boot_pgdir_va) == 0);
    assert(get_page(boot_pgdir_va, 0x0, NULL) == NULL);

    struct Page *p1, *p2;
    p1 = alloc_page();
    assert(page_insert(boot_pgdir_va, p1, 0x0, 0) == 0);

    pte_t *ptep;
    assert((ptep = get_pte(boot_pgdir_va, 0x0, 0)) != NULL);
    assert(pte2page(*ptep) == p1);
    assert(page_ref(p1) == 1);

    ptep = (pte_t *)KADDR(PDE_ADDR(boot_pgdir_va[0]));
    ptep = (pte_t *)KADDR(PDE_ADDR(ptep[0])) + 1;
    assert(get_pte(boot_pgdir_va, PGSIZE, 0) == ptep);

    p2 = alloc_page();
    assert(page_insert(boot_pgdir_va, p2, PGSIZE, PTE_U | PTE_W) == 0);
    assert((ptep = get_pte(boot_pgdir_va, PGSIZE, 0)) != NULL);
    assert(*ptep & PTE_U);
    assert(*ptep & PTE_W);
    assert(boot_pgdir_va[0] & PTE_U);
    assert(page_ref(p2) == 1);

    assert(page_insert(boot_pgdir_va, p1, PGSIZE, 0) == 0);
    assert(page_ref(p1) == 2);
    assert(page_ref(p2) == 0);
    assert((ptep = get_pte(boot_pgdir_va, PGSIZE, 0)) != NULL);
    assert(pte2page(*ptep) == p1);
    assert((*ptep & PTE_U) == 0);

    page_remove(boot_pgdir_va, 0x0);
    assert(page_ref(p1) == 1);
    assert(page_ref(p2) == 0);

    page_remove(boot_pgdir_va, PGSIZE);
    assert(page_ref(p1) == 0);
    assert(page_ref(p2) == 0);

    assert(page_ref(pde2page(boot_pgdir_va[0])) == 1);

    pde_t *pd1 = boot_pgdir_va, *pd0 = page2kva(pde2page(boot_pgdir_va[0]));
    free_page(pde2page(pd0[0]));
    free_page(pde2page(pd1[0]));
    boot_pgdir_va[0] = 0;
    flush_tlb();

    assert(nr_free_store == nr_free_pages());

    cprintf("check_pgdir() succeeded!\n");
}

/*
 * 【框架自检：内核映射与物理页别名】检查受管物理区经直映地址查询得到一致的 PPN，
 * 再让两个临时虚拟地址指向同一物理页，核对通过其中一个地址写入能从另一个读出。
 * 这说明数据属于物理页、地址属于映射。最后还原低地址测试表并核对空闲计数。
 */
static void check_boot_pgdir(void)
{
    size_t nr_free_store;
    pte_t *ptep;
    uintptr_t i;

    nr_free_store = nr_free_pages();

    for (i = PADDR(KERNBASE); i < npage * PGSIZE; i += PGSIZE)
    {
        assert((ptep = get_pte(boot_pgdir_va, (uintptr_t)KADDR(i), 0)) != NULL);
        assert(PTE_ADDR(*ptep) == i);
    }

    assert(boot_pgdir_va[0] == 0);

    struct Page *p;
    p = alloc_page();
    assert(page_insert(boot_pgdir_va, p, 0x100, PTE_W | PTE_R) == 0);
    assert(page_ref(p) == 1);
    assert(page_insert(boot_pgdir_va, p, 0x100 + PGSIZE, PTE_W | PTE_R) == 0);
    assert(page_ref(p) == 2);

    const char *str = "ucore: Hello world!!";
    strcpy((void *)0x100, str);
    assert(strcmp((void *)0x100, (void *)(0x100 + PGSIZE)) == 0);

    *(char *)(page2kva(p) + 0x100) = '\0';
    assert(strlen((const char *)0x100) == 0);

    pde_t *pd1 = boot_pgdir_va, *pd0 = page2kva(pde2page(boot_pgdir_va[0]));
    free_page(p);
    free_page(pde2page(pd0[0]));
    free_page(pde2page(pd1[0]));
    boot_pgdir_va[0] = 0;
    flush_tlb();

    assert(nr_free_store == nr_free_pages());

    cprintf("check_boot_pgdir() succeeded!\n");
}

// perm2str - use string 'u,r,w,-' to present the permission
static const char *perm2str(int perm)
{
    static char str[4];
    str[0] = (perm & PTE_U) ? 'u' : '-';
    str[1] = 'r';
    str[2] = (perm & PTE_W) ? 'w' : '-';
    str[3] = '\0';
    return str;
}

// get_pgtable_items - In [left, right] range of PDT or PT, find a continuous
// linear addr space
//                  - (left_store*X_SIZE~right_store*X_SIZE) for PDT or PT
//                  - X_SIZE=PTSIZE=4M, if PDT; X_SIZE=PGSIZE=4K, if PT
// paramemters:
//  left:        no use ???
//  right:       the high side of table's range
//  start:       the low side of table's range
//  table:       the beginning addr of table
//  left_store:  the pointer of the high side of table's next range
//  right_store: the pointer of the low side of table's next range
//  return value: 0 - not a invalid item range, perm - a valid item range with
//  perm permission
static int get_pgtable_items(size_t left, size_t right, size_t start,
                             uintptr_t *table, size_t *left_store,
                             size_t *right_store)
{
    if (start >= right)
    {
        return 0;
    }
    while (start < right && !(table[start] & PTE_V))
    {
        start++;
    }
    if (start < right)
    {
        if (left_store != NULL)
        {
            *left_store = start;
        }
        int perm = (table[start++] & PTE_USER);
        while (start < right && (table[start] & PTE_USER) == perm)
        {
            start++;
        }
        if (right_store != NULL)
        {
            *right_store = start;
        }
        return perm;
    }
    return 0;
}
