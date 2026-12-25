/*
 * Courier port: end of the firmware after a defect that the stack cannot handle.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/sys/reboot.h>

#include <courier/courier_rs.h>

#ifdef CONFIG_COURIER_EXTENSION
#include <courier/extension.h>
#endif

LOG_MODULE_DECLARE(courier, CONFIG_COURIER_LOG_LEVEL);

#ifdef CONFIG_COURIER_EXTENSION
BUILD_ASSERT(COURIER_EXTENSION_PANIC == COURIER_FATAL_PANIC &&
	     COURIER_EXTENSION_RANDOM == COURIER_FATAL_RANDOM);

static int courier_reason;

static void tell_extensions(unsigned int reason, const struct arch_esf *esf)
{
	STRUCT_SECTION_FOREACH(courier_extension, x) {
		if (x->fatal != NULL) {
			x->fatal(reason, esf, courier_reason);
		}
	}
}
#endif

/*
 * A panic of the Rust library or a failed random number generator ends here. The device
 * resets. The state in RAM can be half changed, the state in storage is consistent at every
 * write, and the state machine restores from storage after the reset.
 *
 * On native_sim the reset ends the process with a non-zero exit code.
 */
FUNC_NORETURN void courier_port_fatal(int reason)
{
	LOG_ERR("fatal %d, reset", reason);
#ifdef CONFIG_COURIER_EXTENSION
	courier_reason = reason;
#ifdef CONFIG_COURIER_RESET_ON_FATAL_ERROR
	/* The kernel collects the registers and calls the handler below. */
	k_panic();
#else
	/* The handler of the application might not reset. */
	tell_extensions(K_ERR_KERNEL_PANIC, NULL);
#endif
#endif
	LOG_PANIC();
	sys_reboot(SYS_REBOOT_COLD);
	/* sys_reboot does not return on a supported platform. */
	for (;;) {
		k_fatal_halt(K_ERR_KERNEL_PANIC);
	}
}

#ifdef CONFIG_COURIER_RESET_ON_FATAL_ERROR
/* Kernel panics, failed assertions, CPU faults and abort() of the C library end here. */
void k_sys_fatal_error_handler(unsigned int reason, const struct arch_esf *esf)
{
#ifdef CONFIG_COURIER_EXTENSION
	/* Before the log: the output of a backend can fail too. */
	tell_extensions(reason, esf);
#endif
	ARG_UNUSED(esf);
	LOG_ERR("kernel fatal error %u, reset", reason);
	LOG_PANIC();
	sys_reboot(SYS_REBOOT_COLD);
	CODE_UNREACHABLE;
}
#endif

#if defined(CONFIG_ARCH_POSIX) && defined(__arm__)
/*
 * native_sim on 32-bit ARM Linux. The precompiled compiler_builtins of the Rust target
 * armv7-unknown-linux-gnueabihf carry unwind tables that name the personality routine of
 * Rust. The library is built with panic = "abort" and without std, so nothing defines the
 * routine and nothing unwinds. This definition satisfies the linker. A call is a defect.
 */
void rust_eh_personality(void)
{
	courier_port_fatal(COURIER_FATAL_PANIC);
}
#endif
