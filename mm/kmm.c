
#include <mm/kmm.h>
#include <mem.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define FRAME_SIZE      _KMM_BLOCK_SIZE
#define FRAME_ALIGN_UP(x)   (((x) + FRAME_SIZE - 1) & ~(FRAME_SIZE - 1))


#define BITS_PER_BYTE 8
#define BYTE_INDEX(bit) ((bit) / BITS_PER_BYTE)
#define BIT_OFFSET(bit) ((bit) % BITS_PER_BYTE)

extern uint32_t kernel_start;
extern uint32_t kernel_end;

static uint8_t *kmm_bitmap = NULL;           
static uint32_t kmm_bitmap_bytes = 0;        
static uint32_t kmm_total_frames = 0;        
static uint32_t kmm_used_frames = 0;         
static bool     kmm_initialized = false;     

static inline bool check_bit(uint32_t frame_index) {
    uint32_t bidx = BYTE_INDEX(frame_index);
    uint8_t  mask = (uint8_t)(1 << BIT_OFFSET(frame_index));
    return (kmm_bitmap[bidx] & mask) != 0;
}
static inline void bit_set(uint32_t frame_index) {
    uint32_t bidx = BYTE_INDEX(frame_index);
    uint8_t  mask = (uint8_t)(1 << BIT_OFFSET(frame_index));
    kmm_bitmap[bidx] |= mask;
}
static inline void reset_bit(uint32_t frame_index) {
    uint32_t bidx = BYTE_INDEX(frame_index);
    uint8_t  mask = (uint8_t)(1u << BIT_OFFSET(frame_index));
    kmm_bitmap[bidx] &= (uint8_t)~mask;
}


static inline e801_memsize_t* kmm_read_e801(void) {
    return (e801_memsize_t*)PHYS_TO_VIRT(MEM_SIZE_LOC);
}
static inline e820_entry_t* kmm_e820_entries(void) {
    return (e820_entry_t*)PHYS_TO_VIRT(MEM_MAP_LOC);
}
static inline uint32_t kmm_e820_count(void) {
    return *(uint32_t*)PHYS_TO_VIRT(MEM_MAP_ENTRY_COUNT_LOC);
}



static bool kmm_check_init(void) {
    if (kmm_initialized) return true;
    e801_memsize_t *mem = kmm_read_e801();
    if (!mem) return true;
    return false;
}

static void kmm_calc_sizes(e801_memsize_t *mem) {
    uint64_t low_size = (uint64_t)mem->memLow;
    uint64_t high_size = (uint64_t)mem->memHigh;

    uint64_t bytes_below = low_size * 1024;
    uint64_t bytes_above = high_size * 64 * 1024;
    uint64_t total_memory_bytes = 1024 * 1024 + bytes_below + bytes_above;

    uint64_t total_frames = total_memory_bytes / FRAME_SIZE;
    if (total_frames == 0) return;

    if (total_frames > 0xFFFFFFFF)
        total_frames = 0xFFFFFFFF;
    kmm_total_frames = (uint32_t)total_frames;

    uint64_t bitmap_size_bytes = (kmm_total_frames + 7) / 8;
    if (bitmap_size_bytes > 0xFFFFFFFF)
        return;

    kmm_bitmap_bytes = (uint32_t)bitmap_size_bytes;
}

static void kmm_setup_bitmap(void) {
    uint32_t kernel_end_addr = (uint32_t)(uintptr_t)(&kernel_end);
    uint32_t kernel_end_phys = (uint32_t)(uintptr_t)VIRT_TO_PHYS(&kernel_end_addr);
    uint32_t bitmap_phys = (uint32_t)FRAME_ALIGN_UP((uint64_t)kernel_end_phys);

    kmm_bitmap = (uint8_t*)PHYS_TO_VIRT(bitmap_phys);
    memset(kmm_bitmap, 0xFF, (size_t)kmm_bitmap_bytes);

    kmm_used_frames = kmm_total_frames;
    kmm_setup_memory_region(bitmap_phys, kmm_bitmap_bytes, true);
}

static void kmm_setup_regions(void) {
    e820_entry_t *entries = kmm_e820_entries();
    uint32_t entry_count = kmm_e820_count();

    for (uint32_t i = 0; i < entry_count; ++i) {
        e820_entry_t *ent = &entries[i];
        uint64_t base = ((uint64_t)ent->baseHigh << 32) | (uint64_t)ent->baseLow;
        uint64_t len  = ((uint64_t)ent->lengthHigh << 32) | (uint64_t)ent->lengthLow;

        if (len == 0)
            continue;

        uint32_t base32 = (uint32_t)base;
        uint32_t size32 = (uint32_t)len;
        bool reserved = (ent->type != 1);
        kmm_setup_memory_region(base32, size32, reserved);
    }

    // mark first 1 MB as reserved
    kmm_setup_memory_region(0x0, 0x100000, true);
}

static void kmm_mark_kernel_region(void) {
    uint32_t kernel_start_addr = (uint32_t)(uintptr_t)(&kernel_start);
    uint32_t kernel_end_addr_32 = (uint32_t)(uintptr_t)(&kernel_end);

    if (kernel_end_addr_32 > kernel_start_addr) {
        uint32_t kstart_phys = (uint32_t)(uintptr_t)VIRT_TO_PHYS(kernel_start_addr);
        uint32_t kend_phys   = (uint32_t)(uintptr_t)VIRT_TO_PHYS(kernel_end_addr_32);
        uint32_t ksize = kend_phys - kstart_phys;
        kmm_setup_memory_region(kstart_phys, ksize, true);
    }
}

static void kmm_reserve_frame_zero(void) {
    if (!check_bit(0)) {
        bit_set(0);
        if (kmm_used_frames < kmm_total_frames)
            kmm_used_frames++;
    }
}

void kmm_init(void) {
    if (kmm_check_init()) return;

    e801_memsize_t *mem = kmm_read_e801();
    if (!mem) return;

    kmm_calc_sizes(mem);
    kmm_setup_bitmap();
    kmm_setup_regions();
    kmm_mark_kernel_region();
    kmm_reserve_frame_zero();

    kmm_initialized = true;
}




static bool region_invalid(uint32_t size) {
    return (size == 0 || kmm_bitmap == NULL);
}

static void calc_frame_bounds(uint32_t base, uint32_t size, 
                              uint64_t *start_frame, uint64_t *end_frame) {
    uint64_t start_addr = (uint64_t)base;
    uint64_t end_addr   = (uint64_t)base + (uint64_t)size;

    *start_frame = start_addr / FRAME_SIZE;
    *end_frame   = (end_addr + FRAME_SIZE - 1) / FRAME_SIZE;

    if (*start_frame >= kmm_total_frames)
        *end_frame = *start_frame; 

    if (*end_frame > kmm_total_frames)
        *end_frame = kmm_total_frames;
}

static void update_frame_usage(uint32_t frame, bool is_reserved) {
    bool cur_used = check_bit(frame);

    if (is_reserved) {
        if (!cur_used) {
            bit_set(frame);
            if (kmm_used_frames < kmm_total_frames)
                kmm_used_frames++;
        }
    } else {
        if (cur_used) {
            reset_bit(frame);
            if (kmm_used_frames > 0)
                kmm_used_frames--;
        }
    }
}

void kmm_setup_memory_region(uint32_t base, uint32_t size, bool is_reserved)
{
    if (region_invalid(size)) 
        return;

    uint64_t start_frame, end_frame;
    calc_frame_bounds(base, size, &start_frame, &end_frame);

    if (end_frame <= start_frame)
        return;

    uint32_t first = (uint32_t)start_frame;
    uint32_t last_excl = (uint32_t)end_frame;  // exclusive

    for (uint32_t f = first; f < last_excl; ++f)
        update_frame_usage(f, is_reserved);
}



static bool frame_alloc_invalid(void) {
    return (!kmm_initialized || kmm_used_frames >= kmm_total_frames);
}

static void* frame_addr_from_index(uint32_t i) {
    return (void*)(uintptr_t)((uint64_t)i * FRAME_SIZE);
}

static void* find_free_frame(void) {
    for (uint32_t i = 1; i < kmm_total_frames; ++i) { 
        if (!check_bit(i)) {
            bit_set(i);
            kmm_used_frames++;
            return frame_addr_from_index(i);
        }
    }
    return NULL;
}

void* kmm_frame_alloc(void)
{
    if (frame_alloc_invalid()) 
        return NULL;

    return find_free_frame();
}



static bool frame_free_invalid(void* phys_addr) {
    if (phys_addr == NULL) return true;
    if (!kmm_initialized) return true;

    uintptr_t addr = (uintptr_t)phys_addr;
    if ((addr % FRAME_SIZE) != 0) return true;   // frame must be 4KB aligned

    uint64_t frame_index = (uint64_t)addr / FRAME_SIZE;
    if (frame_index == 0 || frame_index >= kmm_total_frames)
        return true;

    return false;
}

static void free_frame(uint32_t frame_index) {
    if (!check_bit(frame_index)) 
        return;

    reset_bit(frame_index);
    if (kmm_used_frames > 0)
        kmm_used_frames--;
}

void kmm_frame_free(void* phys_addr)
{
    if (frame_free_invalid(phys_addr))
        return;

    uint64_t frame_index_64 = (uint64_t)(uintptr_t)phys_addr / FRAME_SIZE;  // frame index
    uint32_t frame_index = (uint32_t)frame_index_64;

    free_frame(frame_index);
}




uint32_t kmm_get_total_frames(void) {
    return kmm_total_frames;
}
uint32_t kmm_get_used_frames(void) {
    return kmm_used_frames;
}




