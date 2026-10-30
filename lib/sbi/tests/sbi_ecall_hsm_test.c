/* SPDX-License-Identifier: BSD-2-Clause */

#include <sbi/riscv_asm.h>
#include <sbi/sbi_ecall.h>
#include <sbi/sbi_ecall_interface.h>
#include <sbi/sbi_error.h>
#include <sbi/sbi_trap.h>
#include <sbi/sbi_unit_test.h>

static void hsm_hartid_test(struct sbiunit_test_case *test)
{
	struct sbi_ecall_extension *hsm_ext;
	struct sbi_ecall_return out = { 0 };
	struct sbi_trap_regs regs = { 0 };

	hsm_ext = sbi_ecall_find_extension(SBI_EXT_HSM);
	SBIUNIT_ASSERT_NE(test, hsm_ext, NULL);

	regs.a0 = current_hartid();
	SBIUNIT_ASSERT_EQ(test,
			  hsm_ext->handle(SBI_EXT_HSM,
					  SBI_EXT_HSM_HART_GET_STATUS,
					  &regs, &out),
			  SBI_OK);

#if __riscv_xlen == 64
	regs.a0 |= 1UL << 32;
	SBIUNIT_EXPECT_EQ(test,
			  hsm_ext->handle(SBI_EXT_HSM,
					  SBI_EXT_HSM_HART_GET_STATUS,
					  &regs, &out),
			  SBI_EINVAL);
#endif
}

static struct sbiunit_test_case hsm_tests[] = {
	SBIUNIT_TEST_CASE(hsm_hartid_test),
	SBIUNIT_END_CASE,
};

SBIUNIT_TEST_SUITE(hsm_test_suite, hsm_tests);
