/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2024-2026 SiFive
 */

#include <libfdt.h>
#include <sbi/sbi_error.h>
#include <sbi/sbi_hartmask.h>
#include <sbi/sbi_scratch.h>
#include <sbi_utils/fdt/fdt_cpu.h>
#include <sbi_utils/fdt/fdt_helper.h>

struct fdt_cpu_info {
	int cpu_offset;
	u32 cpu_phandle;
	u32 intc_phandle;
};

static unsigned long fdt_cpu_info_offset;
static u32 fdt_cpu_timebase_frequency;

int fdt_cpu_hartindex_to_offset(u32 hartindex)
{
	struct fdt_cpu_info *info = sbi_scratch_offset_ptr(
		sbi_hartindex_to_scratch(hartindex), fdt_cpu_info_offset);

	if (!fdt_cached_offsets_valid())
		return -FDT_ERR_NOTFOUND;

	return info->cpu_offset;
}

u32 fdt_cpu_phandle_to_hartindex(u32 phandle)
{
	/* Assume phandles do not change, so do not check fdt_cached_offsets_valid() */

	sbi_for_each_hartindex(i) {
		struct fdt_cpu_info *info = sbi_scratch_offset_ptr(
			sbi_hartindex_to_scratch(i), fdt_cpu_info_offset);

		if (info->cpu_phandle == phandle)
			return i;
	}

	return -1U;
}

u32 fdt_cpu_intc_phandle_to_hartindex(u32 phandle)
{
	/* Assume phandles do not change, so do not check fdt_cached_offsets_valid() */

	sbi_for_each_hartindex(i) {
		struct fdt_cpu_info *info = sbi_scratch_offset_ptr(
			sbi_hartindex_to_scratch(i), fdt_cpu_info_offset);

		if (info->intc_phandle == phandle)
			return i;
	}

	return -1U;
}

u32 fdt_cpu_get_timebase_frequency(void)
{
	return fdt_cpu_timebase_frequency;
}

int fdt_cpu_init(const void *fdt)
{
	int cpu_offset, cpus_offset, err, intc_offset, len;
	struct sbi_scratch *scratch;
	struct fdt_cpu_info *info;
	const fdt32_t *val;
	u32 hartid;

	fdt_cpu_info_offset = sbi_scratch_alloc_type_offset(struct fdt_cpu_info);
	if (!fdt_cpu_info_offset)
		return SBI_ENOMEM;

	cpus_offset = fdt_path_offset(fdt, "/cpus");
	if (cpus_offset < 0)
		return SBI_ENOENT;

	val = fdt_getprop(fdt, cpus_offset, "timebase-frequency", &len);
	if (val && len == sizeof(*val))
		fdt_cpu_timebase_frequency = fdt32_to_cpu(*val);

	fdt_for_each_subnode(cpu_offset, fdt, cpus_offset) {
		err = fdt_parse_hart_id(fdt, cpu_offset, &hartid);
		if (err)
			continue;

		/*
		 * There is no need to apply any filters (e.g. disabled nodes)
		 * because those harts will not have an associated hart index.
		 */
		scratch = sbi_hartid_to_scratch(hartid);
		if (!scratch)
			continue;

		info = sbi_scratch_offset_ptr(scratch, fdt_cpu_info_offset);
		info->cpu_offset = cpu_offset;
		info->cpu_phandle = fdt_get_phandle(fdt, cpu_offset);

		fdt_for_each_subnode(intc_offset, fdt, cpu_offset) {
			err = fdt_node_check_compatible(fdt, intc_offset, "riscv,cpu-intc");
			if (err)
				continue;

			info->intc_phandle = fdt_get_phandle(fdt, intc_offset);
			break;
		}
	}

	return 0;

}
