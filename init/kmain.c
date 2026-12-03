// #include <stddef.h>
// #include <stdint.h>
// #include <stdio.h>
// #include <string.h>

// #include <mem.h>

// #include <driver/vga.h>
// #include <driver/keyboard.h>
// #include <driver/serial.h>
// #include <init/gdt.h>
// #include <init/idt.h>
// #include <init/tty.h>
// #include <init/syscall.h>
// #include <interrupts.h>
// #include <utils.h>
// #include <log.h>
// #include <mm/kmm.h>
// #include <mm/vmm.h>
// #include <mm/kheap.h>

// #ifdef TESTING
// extern void start_tests ();
// #endif

// extern uint32_t 	kernel_start; // from linker script
// extern uint32_t 	kernel_end;   // from linker script

// //! this is currently a kernel commandline, built for debugging kernel
// //! add debug commands as needed to the shell interpreter
// extern void shell ();

// static void load_msg ();	//! displays the load msg
// static void tests_msg ();   //! displays the tests msg

// static void hlt ();			//! halts the CPU and disables interrupts

// //! helper to zero out the BSS section
// static void zero_bss ();

// void kmain () 
// {

// 	zero_bss ();	// Zero out the BSS section

// 	tty_init ();	// Initialize the terminal output interface
// 	load_msg ();	// Display the kernel message
	

// 	// Kernel log starts here
// 	LOG_DEBUG ("Kernel size: %d bytes\n", 
// 			  (uintptr_t)&kernel_end - (uintptr_t)&kernel_start);

// 	LOG_P ("Initializing system descriptors...\n");
// 	gdt_init_flat_protected (); // Initialize GDT

// 	LOG_P ("Initializing system interrupts...\n");
// 	setup_x86_interrutps (); // Initialize IDT and PIC

// 	LOG_P ("Initializing kernel memory manager...\n");
// 	kmm_init (); // Initialize the kernel memory manager

// 	LOG_P ("Initializing Virtual memory manager...\n");
// 	vmm_init (); // Initialize the virtual memory manager - DISABLED to prevent infinite loop
// 	LOG_P("VMM done dana dan ....\n");


	
	
// 	// kheap_init();
		
// 	// kheap_init(get_kernel_heap(), heap_area, HEAP_SIZE, HEAP_SIZE, false, false);


// 	// LOG_P ("Initializing terminal input...\n");
// 	// terminal_stdin_init (); // Initialize the terminal input (keyboard)

// 	// LOG_P ("Initializing syscalls interface\n");
// 	// syscall_init (); // Initialize the syscall interface

// 	// LOG_P ("Initializing kernel memory manager...\n");
// 	// kmm_init (); // Initialize the kernel memory manager

	
// 	// vmm_init (); // Initialize the virtual memory manager - DISABLED to prevent infinite loop

// 	//! --- pa1 ^

	

// #ifdef TESTING
// 	LOG_P ("Running kernel tests...\n");
// 	tests_msg (); // Display the tests message
// 	start_tests (); // Run kernel tests
// #endif

// 	// // launch the kernel cli
// 	shell ();
	


// 	hlt ();

// }

// void load_msg () {

// 	printk ("                     ");
// 	terminal_setbg_color (VGA_COLOR_CYAN);
// 	terminal_settext_color (VGA_COLOR_WHITE);
// 	printk (" ~[ leenix1.0 kernel initalizing! ]~ \n\n");
// 	terminal_reset_color ();
// 	printk (" +---------------------------------------------------------------------------+\n");

// }

// void tests_msg () {

// 	printk ("\n +---------------------------------------------------------------------------+\n");
// 	printk ("                     ");
// 	terminal_setbg_color (VGA_COLOR_CYAN);
// 	terminal_settext_color (VGA_COLOR_RED);
// 	printk (" ~[ Starting Kernel Tests! ]~ ");
// 	terminal_reset_color ();
// 	printk("\n\n");
// 	// printk (" +---------------------------------------------------------------------------+\n");

// }

// static void zero_bss () {

// 	extern char kbss_start, kbss_end; // from linker script
// 	memset (&kbss_start, 0, &kbss_end - &kbss_start);

// }

// void hlt () {
	
// 	asm volatile ("cli; hlt");

// }
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <mem.h>
#include <driver/vga.h>
#include <driver/keyboard.h>
#include <driver/serial.h>
#include <init/gdt.h>
#include <init/idt.h>
#include <init/tty.h>
#include <mm/vmm.h>
#include <mm/kmm.h>
#include <mm/kheap.h>
#include <init/syscall.h>
#include <interrupts.h>
#include <utils.h>
#include <log.h>

#ifdef TESTING
extern void start_tests ();
#endif

extern heap_t 		kernel_heap;  // Kernel heap defined in kheap.c
extern uint32_t 	kernel_start; // from linker script
extern uint32_t 	kernel_end;   // from linker script

//! this is currently a kernel commandline, built for debugging kernel
//! add debug commands as needed to the shell interpreter
extern void shell ();

static void load_msg ();	//! displays the load msg
static void tests_msg ();   //! displays the tests msg

static void hlt ();			//! halts the CPU and disables interrupts

//! helper to zero out the BSS section
static void zero_bss ();

void kmain () 
{

	zero_bss ();	// Zero out the BSS section

	tty_init ();	// Initialize the terminal output interface
	load_msg ();	// Display the kernel message

	// Kernel log starts here
	LOG_DEBUG ("Kernel size: %d bytes\n", 
			  (uintptr_t)&kernel_end - (uintptr_t)&kernel_start);

	LOG_P ("Initializing system descriptors...\n");
	gdt_init_flat_protected (); // Initialize GDT

	LOG_P ("Initializing system interrupts...\n");
	setup_x86_interrutps (); // Initialize IDT and PIC

	LOG_P ("Initializing terminal input...\n");
	terminal_stdin_init (); // Initialize the terminal input (keyboard)

	LOG_P ("Initializing syscalls interface\n");
	syscall_init (); // Initialize the syscall interface

	//! --- pa1 ^

	LOG_P ("Initializing kernel memory manager...\n");
	kmm_init (); // Initialize the kernel memory manager
	
	LOG_P ("Initializing virtual memory manager...\n");
	vmm_init (); // Initialize the virtual memory manager

	LOG_P ("Initializing kernel heap...\n");
	kheap_init (&kernel_heap, (void*)KERNEL_HEAP_VIRT, KERNEL_HEAP_SIZE,
	 			KERNEL_HEAP_SIZE, true, false); // Initialize Kernel heap

#ifdef TESTING
	LOG_P ("Running kernel tests...\n");
	tests_msg (); // Display the tests message
	start_tests (); // Run kernel tests
#endif
	
	//! --- pa2 ^


	// // launch the kernel cli
	shell ();

	//! at this point, we should fork a new process
	//! the next step would be to have a basic filesystem
	//! to be able to use the exec syscall
	//! the shell would be the first process to be executed in userland
	//! all the userland processes will be forked from the shell then

	hlt ();

}

void load_msg () {

	printk ("                     ");
	terminal_setbg_color (VGA_COLOR_CYAN);
	terminal_settext_color (VGA_COLOR_WHITE);
	printk (" ~[ leenix1.0 kernel initalizing! ]~ \n\n");
	terminal_reset_color ();
	printk (" +---------------------------------------------------------------------------+\n");

}

void tests_msg () {

	printk ("\n +---------------------------------------------------------------------------+\n");
	printk ("                     ");
	terminal_setbg_color (VGA_COLOR_CYAN);
	terminal_settext_color (VGA_COLOR_RED);
	printk (" ~[ Starting Kernel Tests! ]~ ");
	terminal_reset_color ();
	printk("\n\n");
	// printk (" +---------------------------------------------------------------------------+\n");

}

static void zero_bss () {

	extern char kbss_start, kbss_end; // from linker script
	memset (&kbss_start, 0, &kbss_end - &kbss_start);

}

void hlt () {
	
	asm volatile ("cli; hlt");

}