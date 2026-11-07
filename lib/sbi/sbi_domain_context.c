/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) IPADS@SJTU 2023. All rights reserved.
 */

#include <sbi/sbi_error.h>
#include <sbi/riscv_locks.h>
#include <sbi/riscv_asm.h>
#include <sbi/sbi_console.h>
#include <sbi/sbi_hsm.h>
#include <sbi/sbi_hart.h>
#include <sbi/sbi_hart_protection.h>
#include <sbi/sbi_heap.h>
#include <sbi/sbi_scratch.h>
#include <sbi/sbi_string.h>
#include <sbi/sbi_domain.h>
#include <sbi/sbi_domain_context.h>
#include <sbi/sbi_platform.h>
#include <sbi/sbi_trap.h>
#include <sbi/sbi_timer.h>
#include <sbi/sbi_vector.h>
#include <sbi/sbi_fp.h>

struct hart_context_hext {
	/* Hypervisor state */
	unsigned long hstatus;
	unsigned long hedeleg;
	unsigned long hideleg;
	unsigned long hie;
	unsigned long hgeie;
	u64 henvcfg;
	unsigned long htval;
	unsigned long htinst;
	unsigned long hvip;
	unsigned long hgatp;
	unsigned long hcounteren;
	u64 htimedelta;
	/* Smstateen hypervisor state */
	u64 hstateen[4];
	/* Smaia hypervisor state */
	u64 hvien;
	unsigned long hvictl;
	u64 hviprio1;
	u64 hviprio2;
#if __riscv_xlen == 32
	unsigned long hidelegh;
	unsigned long hviph;
	unsigned long vsieh;
	unsigned long vsiph;
#endif
	/* Guest/VS state */
	unsigned long vsstatus;
	unsigned long vsie;
	unsigned long vstvec;
	unsigned long vsscratch;
	unsigned long vsepc;
	unsigned long vscause;
	unsigned long vstval;
	unsigned long vsip;
	unsigned long vsatp;
	/* Smaia/Sscsrind guest/VS indirect CSR selector */
	unsigned long vsiselect;
};

/** Context representation for a hart within a domain */
struct hart_context {
	/** Trap-related states such as GPRs, mepc, and mstatus */
	struct sbi_trap_context trap_ctx;

	/** Supervisor status register */
	unsigned long sstatus;
	/** Supervisor interrupt enable register */
	unsigned long sie;
	/** Supervisor trap vector base address register */
	unsigned long stvec;
	/** Supervisor scratch register for temporary storage */
	unsigned long sscratch;
	/** Supervisor exception program counter register */
	unsigned long sepc;
	/** Supervisor cause register */
	unsigned long scause;
	/** Supervisor trap value register */
	unsigned long stval;
	/** Supervisor interrupt pending register */
	unsigned long sip;
	/** Supervisor address translation and protection register */
	unsigned long satp;
	/** Counter-enable register */
	unsigned long scounteren;
	/** Supervisor environment configuration register */
	unsigned long senvcfg;
	/** Ssqosid supervisor state */
	unsigned long srmcfg;
	/** Smstateen superviosr state */
	unsigned long sstateen[4];
	/** Smaia/Sscsrind supervisor indirect CSR selector */
	unsigned long siselect;
	/** Smcdeleg/Ssccfg supervisor counter inhibit register */
	unsigned long scountinhibit;

	/** Hypervisor context state */
	struct hart_context_hext hext;
	/** Float context state */
	struct sbi_fp_context fp_ctx;
	/** Vector context state */
	struct sbi_vector_context *vec_ctx;

	/** Reference to the owning domain */
	struct sbi_domain *dom;
	/** Previous context (caller) to jump to during context exits */
	struct hart_context *prev_ctx;
	/** Is context initialized and runnable */
	bool initialized;
};

static struct sbi_domain_state dcstate;

static inline struct hart_context *hart_context_get(struct sbi_domain *dom,
						    u32 hartindex)
{
	struct hart_context **dom_hartindex_to_context_table;

	dom_hartindex_to_context_table = sbi_domain_state_ptr(dom, &dcstate);
	if (!dom_hartindex_to_context_table || !sbi_hartindex_valid(hartindex))
		return NULL;

	return dom_hartindex_to_context_table[hartindex];
}

static void hart_context_set(struct sbi_domain *dom, u32 hartindex,
			     struct hart_context *hc)
{
	struct hart_context **dom_hartindex_to_context_table;

	dom_hartindex_to_context_table = sbi_domain_state_ptr(dom, &dcstate);
	if (!dom_hartindex_to_context_table || !sbi_hartindex_valid(hartindex))
		return;

	dom_hartindex_to_context_table[hartindex] = hc;
}

/** Macro to obtain the current hart's context pointer */
#define hart_context_thishart_get()					\
	hart_context_get(sbi_domain_thishart_ptr(),			\
			 current_hartindex())

/**
 * Switches the HART context from the current domain to the target domain.
 * This includes changing domain assignments and reconfiguring PMP, as well
 * as saving and restoring CSRs and trap states.
 *
 * @param ctx pointer to the current HART context
 * @param dom_ctx pointer to the target domain context
 *
 * @return 0 on success and negative error code on failure
 */
static int switch_to_next_domain_context(struct hart_context *ctx,
					  struct hart_context *dom_ctx)
	MUST_NOT_HOLD(&ctx->dom->assigned_harts_lock)
	MUST_NOT_HOLD(&dom_ctx->dom->assigned_harts_lock)
{
	int rc;
	u32 hartindex = current_hartindex();
	struct sbi_trap_context *trap_ctx;
	struct sbi_domain *current_dom, *target_dom;
	struct sbi_scratch *scratch = sbi_scratch_thishart_ptr();
	bool has_smaia = sbi_hart_has_extension(scratch, SBI_HART_EXT_SMAIA);

	if (!ctx || !dom_ctx || ctx == dom_ctx)
		return SBI_EINVAL;

	current_dom = ctx->dom;
	target_dom = dom_ctx->dom;

	/* Assign current hart to target domain */
	sbi_update_hartindex_to_domain(hartindex, target_dom);

	/* Save current CSR context and restore target domain's CSR context */
	ctx->sstatus	= csr_swap(CSR_SSTATUS, dom_ctx->sstatus);
	ctx->sie	= csr_swap(CSR_SIE, dom_ctx->sie);
	ctx->stvec	= csr_swap(CSR_STVEC, dom_ctx->stvec);
	ctx->sscratch	= csr_swap(CSR_SSCRATCH, dom_ctx->sscratch);
	ctx->sepc	= csr_swap(CSR_SEPC, dom_ctx->sepc);
	ctx->scause	= csr_swap(CSR_SCAUSE, dom_ctx->scause);
	ctx->stval	= csr_swap(CSR_STVAL, dom_ctx->stval);
	ctx->sip	= csr_swap(CSR_SIP, dom_ctx->sip);
	ctx->satp	= csr_swap(CSR_SATP, dom_ctx->satp);
	if (sbi_hart_priv_version(scratch) >= SBI_HART_PRIV_VER_1_10)
		ctx->scounteren = csr_swap(CSR_SCOUNTEREN, dom_ctx->scounteren);

	/* Save and restore Ssqosid state */
	if (sbi_hart_has_extension(scratch, SBI_HART_EXT_SSQOSID))
		ctx->srmcfg	= csr_swap(CSR_SRMCFG, dom_ctx->srmcfg);

	/* Save and restore supervisor Smstateen state.*/
	if (sbi_hart_has_extension(scratch, SBI_HART_EXT_SMSTATEEN)) {
		ctx->sstateen[0] = csr_swap(CSR_SSTATEEN0,
					    dom_ctx->sstateen[0]);
		ctx->sstateen[1] = csr_swap(CSR_SSTATEEN1,
					    dom_ctx->sstateen[1]);
		ctx->sstateen[2] = csr_swap(CSR_SSTATEEN2,
					    dom_ctx->sstateen[2]);
		ctx->sstateen[3] = csr_swap(CSR_SSTATEEN3,
					    dom_ctx->sstateen[3]);
	}

	/* Save and restore Smaia/Sscsrind supervisor indirect CSR selector */
	if (sbi_hart_has_extension(scratch, SBI_HART_EXT_SSCSRIND) || has_smaia)
		ctx->siselect = csr_swap(CSR_SISELECT, dom_ctx->siselect);

	/* Save and restore Smcdeleg/Ssccfg supervisor counter inhibit register */
	if (sbi_hart_has_extension(scratch, SBI_HART_EXT_SSCCFG) &&
	    (csr_read64(CSR_MENVCFG) & ENVCFG_CDE))
		ctx->scountinhibit = csr_swap(CSR_SCOUNTINHIBIT,
					     dom_ctx->scountinhibit);

	/* Save SENVCFG before modifying hypervisor state CSRs. */
	if (sbi_hart_priv_version(scratch) >= SBI_HART_PRIV_VER_1_12)
		ctx->senvcfg = csr_read(CSR_SENVCFG);

	if (misa_extension('H')) {
		/* Save outgoing VS state before modifying hypervisor state CSRs. */
		ctx->hext.vsstatus = csr_read(CSR_VSSTATUS);
		ctx->hext.vsie = csr_read(CSR_VSIE);
		ctx->hext.vstvec = csr_read(CSR_VSTVEC);
		ctx->hext.vsscratch = csr_read(CSR_VSSCRATCH);
		ctx->hext.vsepc = csr_read(CSR_VSEPC);
		ctx->hext.vscause = csr_read(CSR_VSCAUSE);
		ctx->hext.vstval = csr_read(CSR_VSTVAL);
		ctx->hext.vsip = csr_read(CSR_VSIP);
		ctx->hext.vsatp = csr_read(CSR_VSATP);
#if __riscv_xlen == 32
		if (has_smaia) {
			ctx->hext.vsieh = csr_read(CSR_VSIEH);
			ctx->hext.vsiph = csr_read(CSR_VSIPH);
		}
#endif

		/* Save and restore hypervisor state */
		ctx->hext.hstatus = csr_swap(CSR_HSTATUS, dom_ctx->hext.hstatus);
		ctx->hext.hedeleg = csr_swap(CSR_HEDELEG, dom_ctx->hext.hedeleg);
		ctx->hext.hideleg = csr_swap(CSR_HIDELEG, dom_ctx->hext.hideleg);
		ctx->hext.hie = csr_swap(CSR_HIE, dom_ctx->hext.hie);
		ctx->hext.hgeie = csr_swap(CSR_HGEIE, dom_ctx->hext.hgeie);
		if (sbi_hart_priv_version(scratch) >= SBI_HART_PRIV_VER_1_12)
			ctx->hext.henvcfg = csr_swap64(CSR_HENVCFG,
						       dom_ctx->hext.henvcfg);
		ctx->hext.htval = csr_swap(CSR_HTVAL, dom_ctx->hext.htval);
		ctx->hext.htinst = csr_swap(CSR_HTINST, dom_ctx->hext.htinst);
		ctx->hext.hvip = csr_swap(CSR_HVIP, dom_ctx->hext.hvip);
		ctx->hext.hgatp = csr_swap(CSR_HGATP, dom_ctx->hext.hgatp);
		ctx->hext.hcounteren = csr_swap(CSR_HCOUNTEREN, dom_ctx->hext.hcounteren);
		if (sbi_hart_has_extension(scratch, SBI_HART_EXT_ZICNTR)) {
			ctx->hext.htimedelta = csr_swap64(CSR_HTIMEDELTA,
							  dom_ctx->hext.htimedelta);
		} else {
			u64 old_delta = sbi_timer_get_delta();

			sbi_timer_set_delta(dom_ctx->hext.htimedelta);
#if __riscv_xlen == 32
			sbi_timer_set_delta_upper(dom_ctx->hext.htimedelta >> 32);
#endif
			ctx->hext.htimedelta = old_delta;
		}

		/* Save and restore Smaia hypervisor state */
		if (has_smaia) {
#if __riscv_xlen == 32
			ctx->hext.hidelegh = csr_swap(CSR_HIDELEGH,
						      dom_ctx->hext.hidelegh);
			ctx->hext.hviph = csr_swap(CSR_HVIPH,
						   dom_ctx->hext.hviph);
#endif
			ctx->hext.hvien = csr_swap64(CSR_HVIEN,
						     dom_ctx->hext.hvien);
			ctx->hext.hvictl = csr_swap(CSR_HVICTL,
						    dom_ctx->hext.hvictl);
			ctx->hext.hviprio1 = csr_swap64(CSR_HVIPRIO1,
						        dom_ctx->hext.hviprio1);
			ctx->hext.hviprio2 = csr_swap64(CSR_HVIPRIO2,
						        dom_ctx->hext.hviprio2);
		}

		/* Save and restore Smstateen hypervisor state */
		if (sbi_hart_has_extension(scratch, SBI_HART_EXT_SMSTATEEN)) {
			ctx->hext.hstateen[0] = csr_swap64(CSR_HSTATEEN0,
							   dom_ctx->hext.hstateen[0]);
			ctx->hext.hstateen[1] = csr_swap64(CSR_HSTATEEN1,
							   dom_ctx->hext.hstateen[1]);
			ctx->hext.hstateen[2] = csr_swap64(CSR_HSTATEEN2,
							   dom_ctx->hext.hstateen[2]);
			ctx->hext.hstateen[3] = csr_swap64(CSR_HSTATEEN3,
							   dom_ctx->hext.hstateen[3]);
		}

		/* Save and restore Smaia/Sscsrind /VS indirect CSR selector */
		if (sbi_hart_has_extension(scratch, SBI_HART_EXT_SSCSRIND) || has_smaia)
			ctx->hext.vsiselect = csr_swap(CSR_VSISELECT,
						       dom_ctx->hext.vsiselect);

		/* Restore VS state after hypervisor state is restored. */
		csr_write(CSR_VSSTATUS, dom_ctx->hext.vsstatus);
		csr_write(CSR_VSIE, dom_ctx->hext.vsie);
		csr_write(CSR_VSTVEC, dom_ctx->hext.vstvec);
		csr_write(CSR_VSSCRATCH, dom_ctx->hext.vsscratch);
		csr_write(CSR_VSEPC, dom_ctx->hext.vsepc);
		csr_write(CSR_VSCAUSE, dom_ctx->hext.vscause);
		csr_write(CSR_VSTVAL, dom_ctx->hext.vstval);
		csr_write(CSR_VSIP, dom_ctx->hext.vsip);
		csr_write(CSR_VSATP, dom_ctx->hext.vsatp);
#if __riscv_xlen == 32
		if (has_smaia) {
			csr_write(CSR_VSIEH, dom_ctx->hext.vsieh);
			csr_write(CSR_VSIPH, dom_ctx->hext.vsiph);
		}
#endif
	}

	/* Restore SENVCFG after the incoming HENVCFG is active. */
	if (sbi_hart_priv_version(scratch) >= SBI_HART_PRIV_VER_1_12)
		csr_write(CSR_SENVCFG, dom_ctx->senvcfg);

	/* Eager context switch for float */
	if (sbi_hart_has_extension(scratch, SBI_HART_EXT_F) ||
	    sbi_hart_has_extension(scratch, SBI_HART_EXT_D)) {
		sbi_fp_save(&ctx->fp_ctx);
		sbi_fp_restore(&dom_ctx->fp_ctx);
	}

	/* Eager context switch for vector */
	if (sbi_hart_has_extension(scratch, SBI_HART_EXT_V)) {
		sbi_vector_save(ctx->vec_ctx);
		sbi_vector_restore(dom_ctx->vec_ctx);
	}

	/* Save current trap state and restore target domain's trap state */
	trap_ctx = sbi_trap_get_context(scratch);
	sbi_memcpy(&ctx->trap_ctx, trap_ctx, sizeof(*trap_ctx));
	sbi_memcpy(trap_ctx, &dom_ctx->trap_ctx, sizeof(*trap_ctx));

	/*
	 * Re-configure PMP settings for the new domain
	 *
	 * This will internally perform full SFENCE / HFENCE which
	 * is also required for some of the above CSR updates (such
	 * as satp CSR).
	 */
	rc = sbi_hart_protection_reconfigure(scratch, current_dom, target_dom);
	if (rc)
		return rc;

	/* Mark current context structure initialized because context saved */
	ctx->initialized = true;

	/* If target domain context is not initialized or runnable */
	if (!dom_ctx->initialized) {
		/* Startup boot HART of target domain */
		if (current_hartid() == target_dom->boot_hartid)
			sbi_hart_switch_mode(target_dom->boot_hartid,
					     target_dom->next_arg1,
					     target_dom->next_addr,
					     target_dom->next_mode,
					     false);
		else
			sbi_hsm_hart_stop(scratch, true);
	}
	return 0;
}

static int hart_context_init(u32 hartindex)
{
	size_t vec_size;
	struct hart_context *ctx;
	struct sbi_domain *dom;

	sbi_domain_for_each(dom) {
		if (!sbi_hartmask_test_hartindex(hartindex,
						 dom->possible_harts))
			continue;

		ctx = sbi_zalloc(sizeof(struct hart_context));
		if (!ctx)
			return SBI_ENOMEM;

		if (sbi_hart_has_extension(sbi_scratch_thishart_ptr(),
					   SBI_HART_EXT_V)) {
			vec_size = sbi_vector_context_size();

			/* Allocate the vector context pointer */
			ctx->vec_ctx = sbi_zalloc(vec_size);
			if (!ctx->vec_ctx) {
				sbi_free(ctx);
				return SBI_ENOMEM;
			}
		}

		/* Bind context and domain */
		ctx->dom = dom;
		hart_context_set(dom, hartindex, ctx);
	}

	return 0;
}

int sbi_domain_context_enter(struct sbi_domain *dom)
{
	int rc;
	struct hart_context *dom_ctx;
	struct hart_context *ctx = hart_context_thishart_get();
	u32 hartindex = current_hartindex();

	/* Target domain must not be same as the current domain */
	if (!dom || dom == sbi_domain_thishart_ptr())
		return SBI_EINVAL;

	/* Target domain must have current hart as a possible harts */
	if (!sbi_hartmask_test_hartindex(hartindex, dom->possible_harts))
		return SBI_EINVAL;

	/*
	 * If it's first time to call `enter` on the current hart, no
	 * context allocated before. Allocate context for each valid
	 * domain on the current hart.
	 */
	if (!ctx) {
		rc = hart_context_init(hartindex);
		if (rc)
			return rc;

		ctx = hart_context_thishart_get();
		if (!ctx)
			return SBI_EINVAL;
	}

	dom_ctx = hart_context_get(dom, hartindex);
	/* Validate the domain context existence */
	if (!dom_ctx)
		return SBI_EINVAL;

	/* Update target context's previous context to indicate the caller */
	dom_ctx->prev_ctx = ctx;

	return switch_to_next_domain_context(ctx, dom_ctx);
}

int sbi_domain_context_exit(void)
{
	int rc;
	u32 hartindex = current_hartindex();
	struct sbi_domain *dom;
	struct hart_context *ctx = hart_context_thishart_get();
	struct hart_context *dom_ctx, *tmp;

	/*
	 * If it's first time to call `exit` on the current hart, no
	 * context allocated before. Loop through each domain to allocate
	 * its context on the current hart if valid.
	 */
	if (!ctx) {
		rc = hart_context_init(hartindex);
		if (rc)
			return rc;

		ctx = hart_context_thishart_get();
		if (!ctx)
			return SBI_EINVAL;
	}

	dom_ctx = ctx->prev_ctx;
	ctx->prev_ctx = NULL;

	/* If no previous caller context */
	if (!dom_ctx) {
		/* Try to find next uninitialized domain with least initialization order */
		dom_ctx = NULL;
		sbi_domain_for_each(dom) {
			if (dom == sbi_domain_thishart_ptr())
				continue;

			if (!sbi_hartmask_test_hartindex(hartindex, dom->possible_harts))
				continue;

			tmp = hart_context_get(dom, hartindex);
			if (!tmp || tmp->initialized)
				continue;

			if (!dom_ctx || tmp->dom->init_order < dom_ctx->dom->init_order)
				dom_ctx = tmp;
		}
	}
	if (!dom_ctx)
		return SBI_ENOENT;

	return switch_to_next_domain_context(ctx, dom_ctx);
}

int sbi_domain_context_init(void)
{
	/**
	 * Allocate per-domain and per-hart context data.
	 * The data type is "struct hart_context **" whose memory space will be
	 * dynamically allocated by domain_setup_state_one(). Calculate needed
	 * size of memory space here.
	 */
	dcstate.state_size = sizeof(struct hart_context *) * sbi_hart_count();

	return sbi_domain_register_state(&dcstate);
}

void sbi_domain_context_deinit(void)
{
	sbi_domain_unregister_state(&dcstate);
}
