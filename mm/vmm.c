#include <mm/vmm.h>
#include <mm/kmm.h>
#include <mem.h>
#include <mm/pde.h>
#include <mm/pte.h>
#include <string.h>
#include <log.h>







 
#define PAGE_MASK           (~(VMM_PAGE_SIZE - 1))     // used to clear out the offset bits in an address and keep only the page number part
  

#define PHYSMAP_BASE 0xC0000000 



static pagedir_t* g_kernel_pagedir = NULL;
static pagedir_t* g_current_pagedir = NULL;




static inline void invlpg(void* vaddr) {
    asm volatile("invlpg (%0)" :: "r" (vaddr) : "memory");
}





pagedir_t* vmm_get_kerneldir(void) {
    return g_kernel_pagedir;
}

pagedir_t* vmm_get_current_pagedir(void) {
    return g_current_pagedir;
}



static void* alloc_pagedir_frame(void) {
    return kmm_frame_alloc();
}

static void* map_phys_to_virt(void* phys_frame) {
    return PHYS_TO_VIRT(phys_frame);
}

static void clear_pagedir(void* virt_frame) {
    memset(virt_frame, 0, sizeof(pagedir_t));
}

pagedir_t* vmm_create_address_space(void) {
    void* phys_frame = alloc_pagedir_frame();
    if (!phys_frame)
        return NULL;

    void* virt_frame = map_phys_to_virt(phys_frame);
    clear_pagedir(virt_frame);

    return (pagedir_t*)virt_frame;
}





static bool pagedir_invalid(pagedir_t* new_pagedir) {
    return (new_pagedir == NULL);
}

static void load_cr3(uint32_t phys_addr) {
    asm volatile("mov %0, %%cr3" :: "r"(phys_addr) : "memory");
}

static uint32_t pagedir_phys_addr(pagedir_t* pd) {
    return (uint32_t)VIRT_TO_PHYS(pd);
}

bool vmm_switch_pagedir(pagedir_t* new_pagedir) {
    if (pagedir_invalid(new_pagedir))
        return false;

    uint32_t phys_addr = pagedir_phys_addr(new_pagedir);
    load_cr3(phys_addr);

    g_current_pagedir = new_pagedir;
    return true;
}

void vmm_create_pt(pagedir_t* pdir, void* virtual, uint32_t flags) {
    uint32_t pd_index = VMM_DIR_INDEX(virtual);   

    if (PDE_IS_PRESENT(pdir->table[pd_index])) {
        return;
    }

    void* pt_phys_frame = kmm_frame_alloc();
    if (!pt_phys_frame) {
        return; 
    }

    pagetable_t* new_pt_virt = (pagetable_t*)PHYS_TO_VIRT(pt_phys_frame);

    memset(new_pt_virt, 0, sizeof(pagetable_t));

    uint32_t pt_phys_addr = (uint32_t)VIRT_TO_PHYS(new_pt_virt);
    pde_t new_pde = pt_phys_addr | flags;

    pdir->table[pd_index] = new_pde;
}





static uint32_t get_pd_index(void* virt) {
    return VMM_DIR_INDEX(virt);
}

static uint32_t get_pt_index(void* virt) {
    return VMM_TABLE_INDEX(virt);
}

static pagetable_t* get_pt_virt(pagedir_t* pdir, uint32_t pd_index) {
    pde_t pde = pdir->table[pd_index];
    return (pagetable_t*)PHYS_TO_VIRT((void*)PDE_PTABLE_ADDR(pde));
}

static void set_pte(pagetable_t* pt, uint32_t pt_index, void* phys, uint32_t flags) {
    pte_t new_pte = (uint32_t)phys | flags;
    pt->table[pt_index] = new_pte;
}

void vmm_map_page(pagedir_t* pdir, void* virt, void* phys, uint32_t flags) {
    uint32_t pd_index = get_pd_index(virt);
    uint32_t pt_index = get_pt_index(virt);

    vmm_create_pt(pdir, virt, flags | PDE_PRESENT);

    pagetable_t* pt_virt = get_pt_virt(pdir, pd_index);
    set_pte(pt_virt, pt_index, phys, flags);  //set up the PTE
}





static bool pd_not_present(pagedir_t* pdir, uint32_t pd_index) {
    return !PDE_IS_PRESENT(pdir->table[pd_index]);
}

static bool pt_not_present(pagetable_t* pt, uint32_t pt_index) {
    return !PTE_IS_PRESENT(pt->table[pt_index]);
}

static pagetable_t* get_pt_from_pdir(pagedir_t* pdir, uint32_t pd_index) {
    pde_t pde = pdir->table[pd_index];
    return (pagetable_t*)PHYS_TO_VIRT((void*)PDE_PTABLE_ADDR(pde));
}

void* vmm_get_phys_frame(pagedir_t* pdir, void* virt) {
    uint32_t pd_index = get_pd_index(virt);
    uint32_t pt_index = get_pt_index(virt);

    if (pd_not_present(pdir, pd_index))
        return NULL;

    pagetable_t* pt_virt = get_pt_from_pdir(pdir, pd_index);
    if (pt_not_present(pt_virt, pt_index))
        return NULL;

    return (void*)PTE_FRAME_ADDR(pt_virt->table[pt_index]);
}


static void log_fault_cause(uint32_t error_code) {
    if (error_code & 0x1)
        LOG_ERROR("    Present Bit (P): Violation (page present but access not allowed)\n");
    else
        LOG_ERROR("    Present Bit (P): Not Present (page not in memory)\n");

    if (error_code & 0x2)
        LOG_ERROR("    Write/Rd (W/R): Write (fault occurred during write)\n");
    else
        LOG_ERROR("    Write/Rd (W/R): Read (fault occurred during read)\n");

    if (error_code & 0x4)
        LOG_ERROR("    User/Sup (U/S): User (fault originated in user mode)\n");
    else
        LOG_ERROR("    User/Sup (U/S): Supervisor (fault originated in kernel mode)\n");

    if (error_code & 0x8)
        LOG_ERROR("    Reserved Bit (RSVD): Violation (reserved bits set in page entry)\n");
    else
        LOG_ERROR("    Reserved Bit (RSVD): OK\n");

    if (error_code & 0x10)
        LOG_ERROR("    Instruction Fetch (I/D): Yes (fault during instruction fetch)\n");
    else
        LOG_ERROR("    Instruction Fetch (I/D): No\n");
}

void _vmm_page_fault_handler(interrupt_context_t* ctx) {
    uint32_t faulting_address;
    asm volatile("mov %%cr2, %0" : "=r"(faulting_address));

    uint32_t error_code = ctx->error_code;

    LOG_ERROR("Page Fault!\n");
    LOG_ERROR("  Faulting Address: 0x%08x\n", faulting_address);
    LOG_ERROR("  Error Code: 0x%08x\n", error_code);

    log_fault_cause(error_code);

    asm volatile("hlt");
}







static void setup_interrupts(void) {
    LOG_DEBUG("Initializing Virtual Memory Manager...\n");
    register_interrupt_handler(14, _vmm_page_fault_handler);
}

static void halt_on_failure(const char* msg) {
    LOG_ERROR("%s\n", msg);
    asm volatile("hlt");
}

static void map_identity_region(pagedir_t* pdir) {
    for (uint32_t phys = 0; phys < 0x100000; phys += VMM_PAGE_SIZE) {
        vmm_map_page(pdir, (void*)phys, (void*)phys, PDE_PRESENT | PDE_WRITABLE);
    }
}

static void map_phys_to_virt_region(pagedir_t* pdir) {
    uint32_t total_frames = kmm_get_total_frames();
    for (uint32_t i = 0; i < total_frames; ++i) {
        uint32_t phys_addr = i * VMM_PAGE_SIZE;
        void* virt_addr = PHYS_TO_VIRT((void*)phys_addr);
        vmm_map_page(pdir, virt_addr, (void*)phys_addr, PDE_PRESENT | PDE_WRITABLE);
    }
}

static void switch_to_kernel_dir(pagedir_t* kernel_dir) {
    if (!vmm_switch_pagedir(kernel_dir)) {
        halt_on_failure("Failed to switch to kernel page directory.");
    }
}

void vmm_init(void) {
    setup_interrupts();

    g_kernel_pagedir = vmm_create_address_space();   //create kernel page directory
    if (!g_kernel_pagedir)
        halt_on_failure("Failed to create kernel page directory.");

    map_identity_region(g_kernel_pagedir);
    map_phys_to_virt_region(g_kernel_pagedir);
    switch_to_kernel_dir(g_kernel_pagedir);
}



static bool page_alloc_invalid(pte_t* pte) {
    return (pte == NULL);
}

static bool page_already_present(pte_t* pte) {
    return PTE_IS_PRESENT(*pte);
}

static void assign_phys_frame(pte_t* pte, void* phys_frame, uint32_t flags) {
    uint32_t phys_addr = (uint32_t)phys_frame;
    *pte = phys_addr | flags | PTE_PRESENT;
}

int32_t vmm_page_alloc(pte_t* pte, uint32_t flags) {
    if (page_alloc_invalid(pte))
        return -1;

    if (page_already_present(pte))
        return 0;

    void* phys_frame = kmm_frame_alloc();
    if (!phys_frame)
        return -1;

    assign_phys_frame(pte, phys_frame, flags);   //set up the PTE
    return 0;
}


void vmm_page_free(pte_t* pte) {
    if (!pte || !PTE_IS_PRESENT(*pte)) {
        return;
    }

    void* phys_frame = (void*)PTE_FRAME_ADDR(*pte);  // Get physical frame address

    kmm_frame_free(phys_frame);

    
    PTE_UNSET_PRESENT(*pte);  // clear the present bit


}





bool vmm_alloc_single_page(pagedir_t* pdir, void* vaddr_page, uint32_t flags) {
    uint32_t pd_index = VMM_DIR_INDEX(vaddr_page);
    uint32_t pt_index = VMM_TABLE_INDEX(vaddr_page);
    pde_t pde = pdir->table[pd_index];  // Get the PDE
    pagetable_t* pt_virt = (pagetable_t*)PHYS_TO_VIRT((void*)PDE_PTABLE_ADDR(pde));
    pte_t* pte = &pt_virt->table[pt_index];  // Get the PTE
    return (vmm_page_alloc(pte, flags) == 0);
}

void vmm_rollback_region(pagedir_t* pdir, void* start_vaddr, size_t pages_done) {
    for (size_t j = 0; j < pages_done; j++) {
        void* vaddr_rollback = (void*)((uintptr_t)start_vaddr + j * VMM_PAGE_SIZE);
        uint32_t pd_idx_rb = VMM_DIR_INDEX(vaddr_rollback);  // Get the PDE index
        uint32_t pt_idx_rb = VMM_TABLE_INDEX(vaddr_rollback); // Get the PTE index
        pde_t pde_rb = pdir->table[pd_idx_rb];   // Get the PDE
        pagetable_t* pt_virt_rb = (pagetable_t*)PHYS_TO_VIRT((void*)PDE_PTABLE_ADDR(pde_rb));  // Get the page table virtual address
        pte_t* pte_rb = &pt_virt_rb->table[pt_idx_rb];  // Get the PTE
        vmm_page_free(pte_rb);
    }
}



bool vmm_alloc_region(pagedir_t* pdir, void* virtual, size_t size, uint32_t flags) {
    if (!pdir || !virtual || size == 0) {
        return false;
    }

    void* start_vaddr = (void*)((uintptr_t)virtual & PAGE_MASK);
    void* end_vaddr = (void*)(((uintptr_t)virtual + size + VMM_PAGE_SIZE - 1) & PAGE_MASK);
    size_t num_pages = ((uintptr_t)end_vaddr - (uintptr_t)start_vaddr) / VMM_PAGE_SIZE;

    for (size_t i = 0; i < num_pages; i++) {
        void* vaddr_page = (void*)((uintptr_t)start_vaddr + i * VMM_PAGE_SIZE);

        vmm_create_pt(pdir, vaddr_page, flags | PDE_PRESENT);   // Ensure page table exists

        if (!vmm_alloc_single_page(pdir, vaddr_page, flags)) {
            vmm_rollback_region(pdir, start_vaddr, i);
            return false;
        }
    }

    return true;
}









static bool vmm_args_invalid(pagedir_t* pdir, void* virtual, size_t size) {
    return (!pdir || !virtual || size == 0);
}

static bool vmm_is_table_empty(pagetable_t* pt_virt) {
    for (int j = 0; j < VMM_PAGES_PER_TABLE; j++) {
        if (pt_virt->table[j] != 0)
            return false;
    }
    return true;
}

static void vmm_clear_pages(pagedir_t* pdir, void* start_vaddr, size_t num_pages) {
    for (size_t i = 0; i < num_pages; i++) {
        void* vaddr_page = (void*)((uintptr_t)start_vaddr + i * VMM_PAGE_SIZE);  //calculate virtual address of the page
        uint32_t pd_index = VMM_DIR_INDEX(vaddr_page);
        uint32_t pt_index = VMM_TABLE_INDEX(vaddr_page);

        if (!PDE_IS_PRESENT(pdir->table[pd_index]))
            continue;

        pde_t pde = pdir->table[pd_index];
        pagetable_t* pt_virt = (pagetable_t*)PHYS_TO_VIRT((void*)PDE_PTABLE_ADDR(pde));//get page table virtual address
        pte_t* pte = &pt_virt->table[pt_index];

        vmm_page_free(pte);
        pt_virt->table[pt_index] = 0;   // Clear the PTE
        invlpg(vaddr_page); // Invalidate TLB entry
    }
}

static void vmm_cleanup_empty_pts(pagedir_t* pdir, void* start_vaddr, size_t num_pages) {
    for (size_t i = 0; i < num_pages; i++) {
        void* vaddr_page = (void*)((uintptr_t)start_vaddr + i * VMM_PAGE_SIZE);
        uint32_t pd_index = VMM_DIR_INDEX(vaddr_page);

        if (!PDE_IS_PRESENT(pdir->table[pd_index]))
            continue;

        pde_t pde = pdir->table[pd_index];   // Get the PDE
        pagetable_t* pt_virt = (pagetable_t*)PHYS_TO_VIRT((void*)PDE_PTABLE_ADDR(pde));  

        if (vmm_is_table_empty(pt_virt)) {
            void* pt_phys_frame = (void*)PDE_PTABLE_ADDR(pde);
            kmm_frame_free(pt_phys_frame);
            pdir->table[pd_index] = 0;
            invlpg((void*)((uintptr_t)pd_index << 22));   // Invalidate TLB entry for the page table
        }
    }
}

bool vmm_free_region(pagedir_t* pdir, void* virtual, size_t size) {
    if (vmm_args_invalid(pdir, virtual, size)) {
        LOG_ERROR("vmm_free_region: Invalid arguments  skibidi.\n");
        return false;
    }
    //calculating the pages to be freed
    void* start_vaddr = (void*)((uintptr_t)virtual & PAGE_MASK);  
    size_t num_pages = ((uintptr_t)virtual + size + VMM_PAGE_SIZE - 1 - (uintptr_t)start_vaddr) / VMM_PAGE_SIZE;

    vmm_clear_pages(pdir, start_vaddr, num_pages);
    vmm_cleanup_empty_pts(pdir, start_vaddr, num_pages);

    return true;
}









static void* alloc_frame(void) {
    return kmm_frame_alloc();
}

static void free_frame(void* phys) {
    kmm_frame_free(phys);
}

static void* phys_to_virt_map(void* phys) {
    return PHYS_TO_VIRT(phys);
}

static bool copy_page_from_src(pte_t src_pte, void* dst_phys_frame) {
    void* src_data_virt = PHYS_TO_VIRT((void*)PTE_FRAME_ADDR(src_pte));
    void* dst_data_virt = PHYS_TO_VIRT(dst_phys_frame);
    if (!src_data_virt || !dst_data_virt) return false;
    memcpy(dst_data_virt, src_data_virt, VMM_PAGE_SIZE);
    return true;
}

static void rollback_allocations(pagetable_t* new_pt_virt, int upto, void* new_pt_phys_frame) {
    for (int j = 0; j < upto; j++) {
        pte_t prev_pte = new_pt_virt->table[j];
        if (PTE_IS_PRESENT(prev_pte)) {
            free_frame((void*)PTE_FRAME_ADDR(prev_pte));
        }
    }
    free_frame(new_pt_phys_frame);
}

pagetable_t* vmm_clone_pagetable(pagetable_t* src) {
    if (!src) {
        return NULL;
    }

    void* new_pt_phys_frame = alloc_frame();
    if (!new_pt_phys_frame) {
        return NULL;
    }

    pagetable_t* new_pt_virt = (pagetable_t*)phys_to_virt_map(new_pt_phys_frame);  
    if (!new_pt_virt) {
        free_frame(new_pt_phys_frame);
        return NULL;
    }

    memset(new_pt_virt, 0, sizeof(pagetable_t));  // Clear new page table

    for (int i = 0; i < VMM_PAGES_PER_TABLE; i++) {
        pte_t src_pte = src->table[i];

        if (PTE_IS_PRESENT(src_pte)) {
            void* new_data_phys_frame = alloc_frame();  // Allocate frame for data
            if (!new_data_phys_frame) {       // Allocation failed
                rollback_allocations(new_pt_virt, i, new_pt_phys_frame);
                return NULL;
            }

            if (!copy_page_from_src(src_pte, new_data_phys_frame)) {      // Copy failed
                rollback_allocations(new_pt_virt, i, new_pt_phys_frame);
                return NULL;
            }

            new_pt_virt->table[i] = (uint32_t)new_data_phys_frame | PTE_FLAGS(src_pte);  // Set new PTE
        }
    }

    return new_pt_virt;
}






static pagedir_t* get_cur_dir(void) {
    return vmm_get_current_pagedir();
}

static pagedir_t* get_kern_dir(void) {
    return vmm_get_kerneldir();
}

static pagedir_t* alloc_dir(void) {
    return vmm_create_address_space();
}

static bool pde_shallow_copy(int idx, pde_t pde, pagedir_t* kern) {
    return (idx >= (PHYSMAP_BASE >> 22) || (pde == kern->table[idx]));     //check if in physmap or kernel dir
}

static bool clone_and_set_pde(pagedir_t* new_dir, int idx, pde_t cur_pde) {
    pagetable_t* src_pt = (pagetable_t*)PHYS_TO_VIRT((void*)PDE_PTABLE_ADDR(cur_pde));   //extract source page table
    pagetable_t* cloned_pt = vmm_clone_pagetable(src_pt);
    if (!cloned_pt) {
        kmm_frame_free(VIRT_TO_PHYS(new_dir));
        return false;
    }
    uint32_t cloned_phys = (uint32_t)VIRT_TO_PHYS(cloned_pt);
    new_dir->table[idx] = cloned_phys | PDE_FLAGS(cur_pde);
    return true; 
}

pagedir_t* vmm_clone_pagedir(void) {
    pagedir_t* current_dir = get_cur_dir();
    if (!current_dir) return NULL;

    pagedir_t* kernel_dir = get_kern_dir();
    if (!kernel_dir) return NULL;

    pagedir_t* new_dir = alloc_dir();
    if (!new_dir) return NULL;

    for (int i = 0; i < VMM_PAGES_PER_DIR; i++) {
        pde_t current_pde = current_dir->table[i];

        if (PDE_IS_PRESENT(current_pde)) {
            if (pde_shallow_copy(i, current_pde, kernel_dir)) {
                new_dir->table[i] = current_pde;
            } else {
                if (!clone_and_set_pde(new_dir, i, current_pde))
                    return NULL;
            }
        }
    }

    return new_dir;
}
