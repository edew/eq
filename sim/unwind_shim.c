/*
 * libgcc-compatible __register_frame for the sanitizer builds.
 *
 * ASan's unwinder needs _Unwind_Backtrace, which these builds take from
 * LLVM's libunwind. Linking it also makes its __register_frame the one every
 * library sees, and Mesa's llvmpipe JIT calls __register_frame with a whole
 * .eh_frame section, as libgcc expects. libunwind's version accepts a single
 * FDE only, so it rejects the section and prints "bad fde" on stderr, which
 * lands in the golden console logs. These definitions, exported from the
 * executable, take precedence and register the section the way libgcc does.
 */

#include <stdint.h>

void __unw_add_dynamic_eh_frame_section(uintptr_t eh_frame_start);
void __unw_remove_dynamic_eh_frame_section(uintptr_t eh_frame_start);

void __register_frame(const void *begin)
{
	__unw_add_dynamic_eh_frame_section((uintptr_t)begin);
}

void __deregister_frame(const void *begin)
{
	__unw_remove_dynamic_eh_frame_section((uintptr_t)begin);
}
