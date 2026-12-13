/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Zhuxu Ran <zhuxu_ran@zohomail.com>
 */

#include <libfdt.h>
#include <nuclei/nuclei.h>
#include <nuclei/nuclei_pma.h>
#include <sbi/riscv_asm.h>
#include <sbi/sbi_console.h>
#include <sbi/sbi_error.h>
#include <sbi_utils/fdt/fdt_helper.h>

#define MATTRI_MAX_REGIONS	8
#define MATTRI_MIN_REGION_SIZE	0x1000UL

static const int mattri_base_csrs[MATTRI_MAX_REGIONS] = {
	CSR_MATTRI0_BASE, CSR_MATTRI1_BASE, CSR_MATTRI2_BASE, CSR_MATTRI3_BASE,
	CSR_MATTRI4_BASE, CSR_MATTRI5_BASE, CSR_MATTRI6_BASE, CSR_MATTRI7_BASE,
};

static const int mattri_mask_csrs[MATTRI_MAX_REGIONS] = {
	CSR_MATTRI0_MASK, CSR_MATTRI1_MASK, CSR_MATTRI2_MASK, CSR_MATTRI3_MASK,
	CSR_MATTRI4_MASK, CSR_MATTRI5_MASK, CSR_MATTRI6_MASK, CSR_MATTRI7_MASK,
};

static bool not_napot(unsigned long addr, unsigned long size)
{
	return ((size & (size - 1)) || (addr & (size - 1)));
}

static bool pma_entry_is_enabled(unsigned int entry_id)
{
	return csr_read_num(mattri_base_csrs[entry_id]) & MATTRI_BASE_ENA;
}

static int nuclei_pma_set(unsigned long addr, unsigned long size, u8 flags,
			  unsigned int max_entries)
{
	unsigned long base_val, mask_val;
	unsigned int entry_id;

	if (size < MATTRI_MIN_REGION_SIZE || not_napot(addr, size))
		return SBI_EINVAL;

	for (entry_id = 0; entry_id < max_entries; entry_id++) {
		if (!pma_entry_is_enabled(entry_id))
			break;
	}

	if (entry_id == max_entries) {
		sbi_printf("%s: all MATTRI entries have run out\n", __func__);
		return SBI_ENOSPC;
	}

	mask_val = ~(size - 1) & MATTRI_ADDR_MASK;
	base_val = (addr & MATTRI_ADDR_MASK) |
		   (flags & MATTRI_BASE_FLAGS_MASK) | MATTRI_BASE_ENA;

	csr_write_num(mattri_mask_csrs[entry_id], mask_val);
	csr_write_num(mattri_base_csrs[entry_id], base_val);

	return 0;
}

int nuclei_pma_setup_dma_from_fdt(const void *fdt, unsigned int max_entries)
{
	int parent, subnode, rc;
	uint64_t addr, size;

	if (!fdt || !max_entries || max_entries > MATTRI_MAX_REGIONS)
		return SBI_EINVAL;

	parent = fdt_path_offset(fdt, "/reserved-memory");
	if (parent == -FDT_ERR_NOTFOUND)
		return 0;
	if (parent < 0)
		return SBI_EINVAL;

	fdt_for_each_subnode(subnode, fdt, parent) {
		if (!fdt_node_is_enabled(fdt, subnode))
			continue;

		if (fdt_node_check_compatible(fdt, subnode, "shared-dma-pool"))
			continue;

		if (!fdt_getprop(fdt, subnode, "no-map", NULL))
			continue;

		rc = fdt_get_node_addr_size(fdt, subnode, 0, &addr, &size);
		if (rc) {
			sbi_printf("%s: invalid DMA pool reg in %s\n", __func__,
				   fdt_get_name(fdt, subnode, NULL));
			return SBI_EINVAL;
		}

		rc = nuclei_pma_set(addr, size, MATTRI_BASE_NOC, max_entries);
		if (rc) {
			sbi_printf("%s: failed to configure PMA for %s (%d)\n",
				   __func__, fdt_get_name(fdt, subnode, NULL), rc);
			return rc;
		}
	}

	return subnode == -FDT_ERR_NOTFOUND ? 0 : SBI_EINVAL;
}
