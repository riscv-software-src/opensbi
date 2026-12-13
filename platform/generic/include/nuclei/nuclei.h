/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Zhuxu Ran <zhuxu_ran@zohomail.com>
 */

#ifndef __RISCV_NUCLEI_H__
#define __RISCV_NUCLEI_H__

#include <sbi/sbi_bitops.h>

/* Cache control */
#define CSR_MCACHE_CTL			0x7ca
#define  MCACHE_CTL_DC_EN		BIT(16)
#define  MCACHE_CTL_IC_CANCEL_EN	BIT(7)
#define  MCACHE_CTL_IC_PF_EN		BIT(6)
#define  MCACHE_CTL_IC_EN		BIT(0)

/* Supervisor/User mode CCM Control */
#define CSR_CCM_SUEN			0x7ce
#define  CCM_SUEN_SWBALLEN		BIT(25)
#define  CCM_SUEN_SINVLEN		BIT(17)
#define  CCM_SUEN_SINVEN		BIT(9)
#define  CCM_SUEN_SEN			BIT(1)

/* Memory Attribute Tag Registers */
#define CSR_MATTRI0_BASE		0x7f3
#define CSR_MATTRI0_MASK		0x7f4
#define CSR_MATTRI1_BASE		0x7f5
#define CSR_MATTRI1_MASK		0x7f6
#define CSR_MATTRI2_BASE		0x7f9
#define CSR_MATTRI2_MASK		0x7fa
#define CSR_MATTRI3_BASE		0x7fb
#define CSR_MATTRI3_MASK		0x7fc
#define CSR_MATTRI4_BASE		0x7fd
#define CSR_MATTRI4_MASK		0x7fe
#define CSR_MATTRI5_BASE		0xbe0
#define CSR_MATTRI5_MASK		0xbe1
#define CSR_MATTRI6_BASE		0xbe2
#define CSR_MATTRI6_MASK		0xbe3
#define CSR_MATTRI7_BASE		0xbe4
#define CSR_MATTRI7_MASK		0xbe5

/* Address fields shared by BASE and MASK */
#define MATTRI_ADDR_MASK		GENMASK(BITS_PER_LONG - 1, 12)

/* BASE attributes */
#define MATTRI_BASE_SECSHARE		BIT(3)
#define MATTRI_BASE_NOC			BIT(2)
#define MATTRI_BASE_DEV			BIT(1)
#define MATTRI_BASE_ENA			BIT(0)
#define MATTRI_BASE_FLAGS_MASK		GENMASK(3, 0)

#endif /* __RISCV_NUCLEI_H__ */
