/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fdt_cpu.h - Efficient access to CPU information from the devicetree.
 *
 * Copyright (c) 2025-2026 SiFive
 */

#ifndef __FDT_CPU_H__
#define __FDT_CPU_H__

#include <sbi/sbi_types.h>

/**
 * Look up the DT node offset for a given hart
 *
 * This function cannot be called from DT fixup code, as the cached node offset
 * may not be valid at that time.
 *
 * @param hartindex a valid hart index
 *
 * @return the node offset in the FDT, or a negative error code on failure
 */
int fdt_cpu_hartindex_to_offset(u32 hartindex);

/**
 * Look up the hart index for a given CPU DT node phandle
 *
 * @param phandle the phandle of the CPU node
 *
 * @return the hart index, or an invalid hart index on failure
 */
u32 fdt_cpu_phandle_to_hartindex(u32 phandle);

/**
 * Look up the hart index for a given CPU interrupt controller DT node phandle
 *
 * @param phandle the phandle of the CPU interrupt controller node
 *
 * @return the hart index, or an invalid hart index on failure
 */
u32 fdt_cpu_intc_phandle_to_hartindex(u32 phandle);

/**
 * Get the CPU timebase frequency
 *
 * @return the timebase frequency in Hertz if known, or else 0
 */
u32 fdt_cpu_get_timebase_frequency(void);

/**
 * Initialize the cache of CPU node information
 *
 * @param fdt devicetree blob
 *
 * @return 0 on success, or a negative error code on failure
 */
int fdt_cpu_init(const void *fdt);

#endif /* __FDT_CPU_H__ */
