/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Zhuxu Ran <zhuxu_ran@zohomail.com>
 */

#include <nuclei/nuclei.h>
#include <nuclei/nuclei_pma.h>
#include <platform_override.h>
#include <sbi/riscv_asm.h>
#include <sbi/riscv_io.h>
#include <sbi/sbi_domain.h>
#include <sbi_utils/fdt/fdt_helper.h>
#include <sbi_utils/timer/fdt_timer.h>

#define CCM_SUEN_ENABLE         (CCM_SUEN_SEN | CCM_SUEN_SINVEN |             \
                                 CCM_SUEN_SINVLEN | CCM_SUEN_SWBALLEN)
#define MCACHE_CTL_ENABLE       (MCACHE_CTL_IC_EN | MCACHE_CTL_IC_PF_EN |     \
                                 MCACHE_CTL_IC_CANCEL_EN | MCACHE_CTL_DC_EN)

#define DR1V90_MATTRI_COUNT     2

#define TIMER_ADDR              0x68030000

#define TIMER_MTIMECTL_OFFSET   0xff8
#define TIMER_MTIMECTL_CLKSRC   BIT(2)

#define TIMER_MMODE_SIZE        0xd000
#define TIMER_MMODE_ALIGN       0x1000

static int dr1v90_timer_init(void)
{
	void *mtimectl = (void *)(TIMER_ADDR + TIMER_MTIMECTL_OFFSET);
	int rc;

	/* Select core_aon_clk to match the DT timebase-frequency */
	writel(readl(mtimectl) | TIMER_MTIMECTL_CLKSRC, mtimectl);

	rc = fdt_timer_init();
	if (rc)
		return rc;

	/* Merge Timer M-mode regions to save PMP entries */
	return sbi_domain_root_add_memrange(TIMER_ADDR, TIMER_MMODE_SIZE,
					    TIMER_MMODE_ALIGN,
					    SBI_DOMAIN_MEMREGION_MMIO |
					    SBI_DOMAIN_MEMREGION_M_READABLE |
					    SBI_DOMAIN_MEMREGION_M_WRITABLE);
}

static int dr1v90_early_init(bool cold_boot)
{
	int rc;

	rc = generic_early_init(cold_boot);
	if (rc)
		return rc;

	if (!cold_boot)
		return 0;

	/* Configure non-cacheable DMA regions before enabling cache */
	rc = nuclei_pma_setup_dma_from_fdt(fdt_get_address(),
					   DR1V90_MATTRI_COUNT);
	if (rc)
		return rc;

	csr_set(CSR_MCACHE_CTL, MCACHE_CTL_ENABLE);
	csr_write(CSR_CCM_SUEN, CCM_SUEN_ENABLE);

	return 0;
}

static bool dr1v90_single_fw_region(void)
{
	return true;
}

static int dr1v90_platform_init(const void *fdt, int nodeoff,
				const struct fdt_match *match)
{
	generic_platform_ops.early_init = dr1v90_early_init;
	generic_platform_ops.timer_init = dr1v90_timer_init;
	generic_platform_ops.single_fw_region = dr1v90_single_fw_region;

	return 0;
}

static const struct fdt_match anlogic_dr1v90_match[] = {
	{ .compatible = "anlogic,dr1v90" },
	{ /* sentinel */ },
};

const struct fdt_driver anlogic_dr1v90 = {
	.match_table	= anlogic_dr1v90_match,
	.init		= dr1v90_platform_init,
};
