#include <mm/kheap.h>
#include <mm/vmm.h>
#include <mm/kmm.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>


#define MIN_ORDER       5                   
#define MIN_BLOCK_SIZE  (1 << MIN_ORDER)
#define MAGIC_ALLOC     0xABCDEF
#define MAX_ORDERS      32                 


heap_t kernel_heap;
typedef struct hdr {
    uint32_t magic;  
    uint8_t  order;  
} hdr;



typedef struct heap_state {
    uintptr_t base;                      
    uintptr_t end;                       
    size_t    total_size;                
    uint8_t   min_order;                 
    uint8_t   max_order;                 
    uint8_t   num_orders;                
    free_block_hdr *free_lists[MAX_ORDERS]; 
} heap_state;

static heap_state g_kernel_heap_state;    
static heap_t *g_kernel_heap_ptr = NULL;  


static inline uintptr_t align_up_uintptr(uintptr_t a, uintptr_t align) {
    return (a + (align - 1)) & ~(align - 1);
}

static inline uintptr_t align_down_uintptr(uintptr_t a, uintptr_t align) {
    return a & ~(align - 1);
}

static inline size_t order_to_size(uint8_t order) {
    return (size_t)1 << order;
}




static inline uint8_t round_up(size_t size) {
    if (size == 0) return MIN_ORDER;
    uint8_t order = MIN_ORDER;
    size_t block_size = MIN_BLOCK_SIZE;
    while (block_size < size && order < MAX_ORDERS - 1) {
        order++;
        block_size <<= 1;
    }
    return order;
}

static inline int order_to_index(uint8_t order, uint8_t min_order) {
    return (int)order - (int)min_order;
}


static inline uintptr_t buddy_of(uintptr_t base, uintptr_t block_addr, uint8_t order) {
    size_t block_size = order_to_size(order);
    uintptr_t offset = block_addr - base;
    uintptr_t buddy_offset = offset ^ block_size;
    return base + buddy_offset;
}

static inline bool index_valid(heap_state *st, int idx) {
    return idx >= 0 && idx < st->num_orders;
}

static bool remove_block_from_freelist(heap_state *st, uint8_t order, uintptr_t addr) {
    int idx = order_to_index(order, st->min_order);
    if (!index_valid(st, idx)) return false;
    free_block_hdr *prev = NULL;
    free_block_hdr *cur = st->free_lists[idx];
    while (cur) {
        if ((uintptr_t)cur == addr) {
            if (prev) prev->next = cur->next;
            else st->free_lists[idx] = cur->next;
            return true;
        }
        prev = cur;
        cur = cur->next;
    }
    return false;
}






static int get_order_index(heap_state *st, uint8_t order) {
    return order_to_index(order, st->min_order);
}

static bool index_in_range(heap_state *st, int idx) {
    return (idx >= 0 && idx < st->num_orders);
}

static free_block_hdr* fb_from_addr(uintptr_t addr) {
    return (free_block_hdr*)addr;
}

static uintptr_t addr_from_fb(free_block_hdr *fb) {
    return (uintptr_t)fb;
}

static void push_free_block(heap_state *st, uint8_t order, uintptr_t addr) {
    int idx = get_order_index(st, order);
    if (!index_in_range(st, idx)) 
        return;

    free_block_hdr *fb = fb_from_addr(addr);
    fb->next = st->free_lists[idx];
    st->free_lists[idx] = fb;
}

static uintptr_t pop_free_block(heap_state *st, uint8_t order) {
    int idx = get_order_index(st, order);
    if (!index_in_range(st, idx)) 
        return 0;

    free_block_hdr *fb = st->free_lists[idx];
    if (!fb) 
        return 0;

    st->free_lists[idx] = fb->next;
    return addr_from_fb(fb);
}

static bool is_block_in_freelist(heap_state *st, uint8_t order, uintptr_t addr) {
    int idx = get_order_index(st, order);
    if (!index_in_range(st, idx)) 
        return false;

    free_block_hdr *cur = st->free_lists[idx];
    while (cur) {
        if (addr_from_fb(cur) == addr) 
            return true;
        cur = cur->next;
    }
    return false;
}











static bool kheap_args_invalid(heap_t *heap, void *start, size_t size) {
    return (!heap || !start || size < MIN_BLOCK_SIZE);
}

static pagedir_t* kheap_get_kernel_dir(void) {
    return vmm_get_kerneldir();
}

static uint32_t kheap_calc_vmm_flags(bool is_supervisor) {
    uint32_t flags = PTE_PRESENT | PTE_WRITABLE;
    if (!is_supervisor) flags |= PTE_USER;
    return flags;
}

static bool kheap_map_region(pagedir_t *kernel_dir, void *start, size_t size, uint32_t flags) {
    return vmm_alloc_region(kernel_dir, start, size, flags);
}

static void kheap_compute_orders(size_t total_size, uint8_t *out_max_order, uint8_t *out_num_orders) {
    uint8_t max_order = MIN_ORDER;
    size_t block_size = MIN_BLOCK_SIZE;

    while ((block_size << 1) <= total_size && (max_order + 1) < MAX_ORDERS) {
        block_size <<= 1;
        max_order++;
    }

    uint8_t num_orders = max_order - MIN_ORDER + 1;
    *out_max_order = max_order;
    *out_num_orders = num_orders;
}

static void kheap_clear_state(heap_state *st) {
    memset(st, 0, sizeof(*st));  //clear the heap state
}

static void kheap_init_state_fields(heap_state *st, uintptr_t aligned_start, uintptr_t aligned_end, size_t total_size, uint8_t max_order, uint8_t num_orders) {
    st->base = aligned_start;
    st->end = aligned_end;
    st->total_size = total_size;
    st->min_order = MIN_ORDER;
    st->max_order = max_order;
    st->num_orders = num_orders;

    for (int i = 0; i < MAX_ORDERS; ++i) {
        st->free_lists[i] = NULL;
    }
}

static void kheap_finalize(heap_t *heap, heap_state *st, uintptr_t aligned_start, uintptr_t aligned_end, size_t total_size, size_t max_size, bool is_supervisor, bool is_readonly) {
    push_free_block(st, st->max_order, st->base);

    heap->state = (void*)st;
    heap->start = aligned_start;
    heap->end = aligned_end;
    heap->max_size = (uint32_t)max_size;
    heap->is_supervisor = is_supervisor ? 1 : 0;
    heap->is_readonly = is_readonly ? 1 : 0;

    g_kernel_heap_ptr = heap;

    memset((void*)aligned_start, 0, total_size);  //clear heap memory
}

void kheap_init(heap_t *heap, void *start, size_t size, size_t max_size, bool is_supervisor, bool is_readonly) {
    if (kheap_args_invalid(heap, start, size)) {
        return;
    }

    pagedir_t *kernel_dir = kheap_get_kernel_dir();
    if (!kernel_dir) {
        return;
    }

    uint32_t vmm_flags = kheap_calc_vmm_flags(is_supervisor);
    if (!kheap_map_region(kernel_dir, start, size, vmm_flags)) {
        return;
    }

    heap_state *st = &g_kernel_heap_state;
    kheap_clear_state(st);

    uintptr_t s = (uintptr_t)start;
    uintptr_t aligned_start = align_up_uintptr(s, MIN_BLOCK_SIZE);
    uintptr_t end_addr = s + size;
    uintptr_t aligned_end = align_down_uintptr(end_addr, MIN_BLOCK_SIZE);

    if (aligned_end <= aligned_start) {
        heap->state = NULL;
        return;
    }

    size_t total_size = aligned_end - aligned_start;

    uint8_t max_order;
    uint8_t num_orders;
    kheap_compute_orders(total_size, &max_order, &num_orders);

    kheap_init_state_fields(st, aligned_start, aligned_end, total_size, max_order, num_orders);

    kheap_finalize(heap, st, aligned_start, aligned_end, total_size, max_size, is_supervisor, is_readonly);
}




void* kmalloc(heap_t *heap, size_t size) {
    if (!heap || size == 0) 
        return NULL;
    
    heap_state *st = (heap_state*)heap->state;
    if (!st) 
        return NULL;

    size_t required = size + sizeof(hdr);

    uint8_t target_order = round_up(required);
    if (target_order < st->min_order) 
        target_order = st->min_order;
    
    if (target_order > st->max_order) 
        return NULL;

    uint8_t found_order;
    for (found_order = target_order; found_order <= st->max_order; ++found_order) {
        int idx = order_to_index(found_order, st->min_order);
        if (idx >= 0 && idx < st->num_orders && st->free_lists[idx]) {
            break;
        }
    }
    
    if (found_order > st->max_order) 
        return NULL; 

    uintptr_t block_addr = pop_free_block(st, found_order);
    if (!block_addr)
        return NULL;
    
    for (uint8_t cur_order = found_order; cur_order > target_order; --cur_order) {
        
        size_t half_size = order_to_size(cur_order - 1);
        uintptr_t buddy_addr = block_addr + half_size;
        
        push_free_block(st, cur_order - 1, buddy_addr);
    }

    hdr *header = (hdr*)block_addr;
    header->magic = MAGIC_ALLOC;
    header->order = target_order;

    void *user_ptr = (void*)(block_addr + sizeof(hdr));
    
    size_t payload_size = order_to_size(target_order) - sizeof(hdr);
    if (payload_size > size) 
        payload_size = size;
    memset(user_ptr, 0, payload_size);

    return user_ptr;
}





static bool kfree_args_invalid(heap_t *heap, void *ptr) {
    return (!heap || !ptr);
}

static heap_state* kfree_get_state(heap_t *heap) {
    return (heap_state*)heap->state;
}

static bool kfree_addr_in_range(heap_state *st, uintptr_t addr) {
    return !(addr < st->base || addr >= st->end);
}

static uintptr_t kfree_block_addr_from_user(void *ptr) {
    return (uintptr_t)ptr - sizeof(hdr);
}

static hdr* kfree_hdr_from_block(uintptr_t block_addr) {
    return (hdr*)block_addr;
}

static bool kfree_order_valid(heap_state *st, uint8_t order) {
    return (order >= st->min_order && order <= st->max_order);
}

static void kfree_clear_magic(hdr *header) {
    header->magic = 0;
}

static void kfree_coalesce(heap_state *st, uintptr_t *current_block, uint8_t *current_order) {
    while (*current_order < st->max_order) {
        uintptr_t buddy_addr = buddy_of(st->base, *current_block, *current_order);

        if (!is_block_in_freelist(st, *current_order, buddy_addr)) {
            break;
        }

        remove_block_from_freelist(st, *current_order, buddy_addr);

        if (buddy_addr < *current_block) {
            *current_block = buddy_addr;
        }

        (*current_order)++;
    }
}

void kfree(heap_t *heap, void *ptr) {
    if (kfree_args_invalid(heap, ptr)) return;

    heap_state *st = kfree_get_state(heap);
    if (!st) return;

    uintptr_t user_addr = (uintptr_t)ptr;
    if (!kfree_addr_in_range(st, user_addr)) return;

    uintptr_t block_addr = kfree_block_addr_from_user(ptr);
    if (block_addr < st->base) return;

    hdr *header = kfree_hdr_from_block(block_addr);
    if (header->magic != MAGIC_ALLOC) return;

    uint8_t order = header->order;
    if (!kfree_order_valid(st, order)) return;

    kfree_clear_magic(header);

    uintptr_t current_block = block_addr;
    uint8_t current_order = order;

    kfree_coalesce(st, &current_block, &current_order);

    push_free_block(st, current_order, current_block);
}




static bool krealloc_heap_invalid(heap_t *heap) {
    return (heap == NULL);
}

static heap_state* krealloc_get_state(heap_t *heap) {
    return (heap_state*)heap->state;
}

static bool krealloc_addr_in_range(heap_state *st, uintptr_t addr) {
    return !(addr < st->base || addr >= st->end);   //address is within heap range
}

static hdr* krealloc_hdr_from_ptr(void *ptr) {
    return (hdr*)((uintptr_t)ptr - sizeof(hdr));
}

static size_t krealloc_capacity_from_order(uint8_t order) {
    return order_to_size(order) - sizeof(hdr);
}

static void* krealloc_do_alloc_copy_free(heap_t *heap, void *old_ptr, size_t copy_size, size_t new_size) {
    void *new_ptr = kmalloc(heap, new_size);  //allocate new block
    if (!new_ptr) return NULL;
    memcpy(new_ptr, old_ptr, copy_size);  //copy data
    kfree(heap, old_ptr);
    return new_ptr;
}

void* krealloc(heap_t *heap, void *ptr, size_t new_size) {
    if (krealloc_heap_invalid(heap)) return NULL;

    if (ptr == NULL) {  
        return kmalloc(heap, new_size);  
    }

    if (new_size == 0) {
        kfree(heap, ptr);
        return NULL;
    }

    heap_state *st = krealloc_get_state(heap);
    if (!st) return NULL;

    uintptr_t user_addr = (uintptr_t)ptr;
    if (!krealloc_addr_in_range(st, user_addr)) {  //address is within heap range
        return NULL;
    }

    hdr *header = krealloc_hdr_from_ptr(ptr);  // points to the header
    if (header->magic != MAGIC_ALLOC) {
        return NULL;
    }

    uint8_t current_order = header->order;
    size_t current_capacity = krealloc_capacity_from_order(current_order);

    if (current_capacity >= new_size) {
        return ptr;
    }

    size_t copy_size;
    if (current_capacity < new_size) {
        copy_size = current_capacity;
    } else {
        copy_size = new_size;
    }

    return krealloc_do_alloc_copy_free(heap, ptr, copy_size, new_size);
}






heap_t* get_kernel_heap(void) {
    return g_kernel_heap_ptr;
}



void free(void *ptr) {
    heap_t *heap = get_kernel_heap();
    if (heap) kfree(heap, ptr);
}

