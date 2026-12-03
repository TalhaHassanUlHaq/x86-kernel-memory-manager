#ifndef _VMM_H
#define _VMM_H
//*****************************************************************************
//*
//*  @file		vmm.h
//*  @author    
//*  @brief	    Defines the interface for the virtual memory manager (VMM).
//*  @version	
//*
//****************************************************************************/
//-----------------------------------------------------------------------------
// 		REQUIRED HADERS
//-----------------------------------------------------------------------------

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#include <interrupts.h>

#include <mm/pde.h>
#include <mm/pte.h>

//-----------------------------------------------------------------------------
// 		INTERFACE DEFINES/TYPES
//-----------------------------------------------------------------------------

#define VMM_PAGE_SIZE           4096    //! 4KB page size
#define VMM_PAGES_PER_TABLE     1024    //! 1024 entries per page table
#define VMM_PAGES_PER_DIR       1024    //! 1024 entries per page directory

// Helper macros for address translation
#define VMM_DIR_INDEX(addr)     (((uintptr_t)(addr) >> 22) & 0x3FF)
#define VMM_TABLE_INDEX(addr)   (((uintptr_t)(addr) >> 12) & 0x3FF)

//-----------------------------------------------------------------------------
// 		INTERFACE DATA STRUCTURES
//-----------------------------------------------------------------------------

//! represents a single page table in memory
typedef struct {

    //! array of page table entries 
    pte_t       table[ VMM_PAGES_PER_TABLE ];

} pagetable_t;

//! represents a page directory
typedef struct {

    //! array of page directory entries
    pde_t       table[ VMM_PAGES_PER_DIR ];

} pagedir_t;

//-----------------------------------------------------------------------------
// 		INTERFACE FUNCTION PROTOTYPES
//-----------------------------------------------------------------------------


pagedir_t* vmm_get_kerneldir(void);
pagedir_t* vmm_get_current_pagedir(void);
pagedir_t* vmm_create_address_space(void);
bool vmm_switch_pagedir(pagedir_t* new_pagedir);
void vmm_create_pt(pagedir_t* pdir, void* virtual, uint32_t flags);
void vmm_map_page(pagedir_t* pdir, void* virtual, void* physical, uint32_t flags);
void* vmm_get_phys_frame(pagedir_t* pdir, void* virtual);
void _vmm_page_fault_handler(interrupt_context_t* ctx);
void vmm_init(void);
int32_t vmm_page_alloc(pte_t* pte, uint32_t flags);
void vmm_page_free(pte_t* pte);
bool vmm_alloc_region(pagedir_t* pdir, void* virtual, size_t size, uint32_t flags);
bool vmm_free_region(pagedir_t* pdir, void* virtual, size_t size);
pagetable_t* vmm_clone_pagetable(pagetable_t* src);
pagedir_t* vmm_clone_pagedir(void);

//*****************************************************************************
//**
//** 	END vmm.h
//**
//*****************************************************************************

#endif // _VMM_H