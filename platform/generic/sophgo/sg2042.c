/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Authors:
 *   Inochi Amaoto <inochiama@outlook.com>
 *
 */

#include <platform_override.h>
#include <thead/c9xx_errata.h>
#include <thead/c9xx_pmu.h>
#include <sbi/sbi_const.h>
#include <sbi/sbi_domain.h>
#include <sbi/sbi_platform.h>
#include <sbi/sbi_scratch.h>
#include <sbi/sbi_string.h>
#include <sbi_utils/fdt/fdt_helper.h>
#include <sbi_utils/timer/aclint_mtimer.h>

#define SOPHGO_SG2042_TIMER_BASE	0x70ac000000ULL
#define SOPHGO_SG2042_TIMER_SIZE	0x10000UL
#define SOPHGO_SG2042_TIMER_NUM		16

static int sophgo_sg2042_early_init(bool cold_boot)
{
	int rc;

	rc = generic_early_init(cold_boot);
	if (rc)
		return rc;

	thead_register_tlb_flush_trap_handler();

	return 0;
}

static int sophgo_sg2042_extensions_init(bool cold_boot)
{
	int rc;

	rc = generic_extensions_init(cold_boot);
	if (rc)
		return rc;

	/*
	 * SG2042 has 16 separate timers. Add one combined region before the
	 * MTIMER driver adds the individual regions.
	 */
	if (cold_boot) {
		rc = sbi_domain_root_add_memrange(
				(ulong)SOPHGO_SG2042_TIMER_BASE,
				SOPHGO_SG2042_TIMER_SIZE *
				SOPHGO_SG2042_TIMER_NUM,
				MTIMER_REGION_ALIGN,
				(SBI_DOMAIN_MEMREGION_MMIO |
				 SBI_DOMAIN_MEMREGION_M_READABLE |
				 SBI_DOMAIN_MEMREGION_M_WRITABLE));
		if (rc)
			return rc;
	}

	return 0;
}

static int sophgo_sg2042_platform_init(const void *fdt, int nodeoff, const struct fdt_match *match)
{
	generic_platform_ops.early_init = sophgo_sg2042_early_init;
	generic_platform_ops.extensions_init = sophgo_sg2042_extensions_init;
	generic_platform_ops.pmu_init = thead_c9xx_pmu_init;

	return 0;
}

static const struct fdt_match sophgo_sg2042_match[] = {
	{ .compatible = "sophgo,sg2042" },
	{ },
};

const struct fdt_driver sophgo_sg2042 = {
	.match_table		= sophgo_sg2042_match,
	.init			= sophgo_sg2042_platform_init,
};
