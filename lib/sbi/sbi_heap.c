/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2023 Ventana Micro Systems Inc.
 *
 * Authors:
 *   Anup Patel<apatel@ventanamicro.com>
 */

#include <sbi/riscv_locks.h>
#include <sbi/sbi_bitops.h>
#include <sbi/sbi_error.h>
#include <sbi/sbi_heap.h>
#include <sbi/sbi_list.h>
#include <sbi/sbi_scratch.h>
#include <sbi/sbi_string.h>

/* Minimum size and alignment of heap allocations */
#define HEAP_ALLOC_ALIGN		64

/* Number of heap nodes to allocate at once */
#define HEAP_NODE_BATCH_SIZE		8

/* Size in bytes of a batch of heap nodes */
#define HEAP_NODE_BATCH_TOTAL_SIZE	(HEAP_NODE_BATCH_SIZE * sizeof(struct heap_node))

struct heap_node {
	struct sbi_dlist head;
	unsigned long addr;
	unsigned long size;
};

_Static_assert(HEAP_NODE_BATCH_TOTAL_SIZE % HEAP_ALLOC_ALIGN == 0,
		"Allocating nodes must maintain heap alignment");

struct sbi_heap_control {
	spinlock_t lock;
	unsigned long size GUARDED_BY(&lock);
	unsigned long resv GUARDED_BY(&lock);
	struct sbi_dlist free_node_list GUARDED_BY(&lock);
	struct sbi_dlist free_space_list GUARDED_BY(&lock);
	struct sbi_dlist used_space_list GUARDED_BY(&lock);
};

struct sbi_heap_control global_hpctrl;

static bool alloc_nodes(struct sbi_heap_control *hpctrl) MUST_HOLD(&hpctrl->lock)
{
	struct heap_node *n, *new = NULL;

	/* alloc_with_align() requires at most two free nodes */
	if (hpctrl->free_node_list.next != hpctrl->free_node_list.prev)
		return true;

	sbi_list_for_each_entry_reverse(n, &hpctrl->free_space_list, head) {
		if (n->size >= HEAP_NODE_BATCH_TOTAL_SIZE) {
			n->size -= HEAP_NODE_BATCH_TOTAL_SIZE;
			if (!n->size) {
				sbi_list_del(&n->head);
				sbi_list_add_tail(&n->head, &hpctrl->free_node_list);
			}
			new = (void *)(n->addr + n->size);
			break;
		}
	}
	if (!new)
		return false;

	for (size_t i = 0; i < HEAP_NODE_BATCH_SIZE; i++)
		sbi_list_add_tail(&new[i].head, &hpctrl->free_node_list);
	hpctrl->resv += HEAP_NODE_BATCH_TOTAL_SIZE;

	return true;
}

static void *alloc_with_align(struct sbi_heap_control *hpctrl, size_t align,
			      size_t size)
	MUST_NOT_HOLD(&hpctrl->lock)
{
	void *ret = NULL;
	struct heap_node *n, *np;
	unsigned long lowest_aligned;
	size_t pad;

	if (!size)
		return NULL;

	size += align - 1;
	size &= ~((unsigned long)align - 1);

	spin_lock(&hpctrl->lock);

	/* Ensure at least two free nodes are available for use below */
	if (!alloc_nodes(hpctrl))
		goto out;

	np = NULL;
	sbi_list_for_each_entry(n, &hpctrl->free_space_list, head) {
		lowest_aligned = ROUNDUP(n->addr, align);
		pad = lowest_aligned - n->addr;

		if (size + pad <= n->size) {
			np = n;
			break;
		}
	}
	if (!np)
		goto out;

	if (pad) {
		n = sbi_list_first_entry(&hpctrl->free_node_list,
					 struct heap_node, head);
		sbi_list_del(&n->head);

		n->addr = np->addr;
		n->size = pad;
		sbi_list_add_tail(&n->head, &np->head);

		np->addr += pad;
		np->size -= pad;
	}

	if (size < np->size) {
		n = sbi_list_first_entry(&hpctrl->free_node_list,
					 struct heap_node, head);
		sbi_list_del(&n->head);

		n->addr = np->addr + size;
		n->size = np->size - size;
		sbi_list_add(&n->head, &np->head);

		np->size = size;
	}

	sbi_list_del(&np->head);
	sbi_list_add_tail(&np->head, &hpctrl->used_space_list);
	ret = (void *)np->addr;

out:
	spin_unlock(&hpctrl->lock);

	return ret;
}

void *sbi_malloc_from(struct sbi_heap_control *hpctrl, size_t size)
{
	return alloc_with_align(hpctrl, HEAP_ALLOC_ALIGN, size);
}

void *sbi_aligned_alloc_from(struct sbi_heap_control *hpctrl,
			     size_t alignment, size_t size)
{
	if (alignment < HEAP_ALLOC_ALIGN)
		alignment = HEAP_ALLOC_ALIGN;

	/* Make sure alignment is power of two */
	if ((alignment & (alignment - 1)) != 0)
		return NULL;

	/* Make sure size is multiple of alignment */
	if (size % alignment != 0)
		return NULL;

	return alloc_with_align(hpctrl, alignment, size);
}

void *sbi_zalloc_from(struct sbi_heap_control *hpctrl, size_t size)
{
	void *ret = sbi_malloc_from(hpctrl, size);

	if (ret)
		sbi_memset(ret, 0, size);
	return ret;
}

void sbi_free_from(struct sbi_heap_control *hpctrl, void *ptr)
{
	struct heap_node *n, *np;

	if (!ptr)
		return;

	spin_lock(&hpctrl->lock);

	np = NULL;
	sbi_list_for_each_entry(n, &hpctrl->used_space_list, head) {
		if ((n->addr <= (unsigned long)ptr) &&
		    ((unsigned long)ptr < (n->addr + n->size))) {
			np = n;
			break;
		}
	}
	if (!np) {
		spin_unlock(&hpctrl->lock);
		return;
	}

	sbi_list_del(&np->head);

	sbi_list_for_each_entry(n, &hpctrl->free_space_list, head) {
		if ((np->addr + np->size) == n->addr) {
			n->addr = np->addr;
			n->size += np->size;
			sbi_list_add_tail(&np->head, &hpctrl->free_node_list);
			np = NULL;
			break;
		} else if (np->addr == (n->addr + n->size)) {
			n->size += np->size;
			sbi_list_add_tail(&np->head, &hpctrl->free_node_list);
			np = NULL;
			break;
		} else if ((n->addr + n->size) < np->addr) {
			sbi_list_add(&np->head, &n->head);
			np = NULL;
			break;
		}
	}
	if (np)
		sbi_list_add_tail(&np->head, &hpctrl->free_space_list);

	spin_unlock(&hpctrl->lock);
}

void sbi_heap_get_info(struct sbi_heap_control *hpctrl, struct sbi_heap_info *info)
	MUST_NOT_HOLD(&hpctrl->lock)
{
	unsigned long free = 0;
	struct heap_node *n;

	spin_lock(&hpctrl->lock);

	sbi_list_for_each_entry(n, &hpctrl->free_space_list, head)
		free += n->size;

	info->size = hpctrl->size;
	info->resv = hpctrl->resv;
	info->used = hpctrl->size - hpctrl->resv - free;
	info->free = free;

	spin_unlock(&hpctrl->lock);
}

int sbi_heap_grow(struct sbi_heap_control *hpctrl, unsigned long base, unsigned long size)
	MUST_NOT_HOLD(&hpctrl->lock)
{
	unsigned long end, unaligned_size = size;
	struct heap_node *n;

	/* Allocate a batch of nodes up front to bootstrap the lists */
	end = (base + size - HEAP_NODE_BATCH_TOTAL_SIZE) & -HEAP_ALLOC_ALIGN;
	base = BIT_ALIGN(base, HEAP_ALLOC_ALIGN);
	size = end - base;
	if (base > end)
		return SBI_EINVAL;

	/* Use the first node from the batch for the added free space */
	n = (struct heap_node *)end;
	n->addr = base;
	n->size = size;

	spin_lock(&hpctrl->lock);

	sbi_list_add_tail(&n->head, &hpctrl->free_space_list);

	/* ...and record the remainder of the batch as free nodes */
	for (size_t i = 1; i < HEAP_NODE_BATCH_SIZE; i++)
		sbi_list_add_tail(&n[i].head, &hpctrl->free_node_list);

	hpctrl->size += unaligned_size;
	hpctrl->resv += unaligned_size - size;

	spin_unlock(&hpctrl->lock);

	return SBI_OK;
}

static void sbi_heap_init_new(struct sbi_heap_control *hpctrl)
	NO_THREAD_SAFETY_ANALYSIS
{
	SPIN_LOCK_INIT(hpctrl->lock);
	SBI_INIT_LIST_HEAD(&hpctrl->free_node_list);
	SBI_INIT_LIST_HEAD(&hpctrl->free_space_list);
	SBI_INIT_LIST_HEAD(&hpctrl->used_space_list);
}

int sbi_heap_init(struct sbi_scratch *scratch)
{
	/* Sanity checks on heap offset and size */
	if (!scratch->fw_heap_size ||
	    (scratch->fw_heap_offset < scratch->fw_rw_offset) ||
	    (scratch->fw_size < (scratch->fw_heap_offset + scratch->fw_heap_size)))
		return SBI_EINVAL;

	sbi_heap_init_new(&global_hpctrl);

	return sbi_heap_grow(&global_hpctrl,
			     scratch->fw_start + scratch->fw_heap_offset,
			     scratch->fw_heap_size);
}

int sbi_heap_alloc_new(struct sbi_heap_control **hpctrl)
{
	struct sbi_heap_control *heap;

	heap = sbi_zalloc(sizeof(*heap));
	if (!heap)
		return SBI_ENOMEM;

	sbi_heap_init_new(heap);

	*hpctrl = heap;

	return SBI_OK;
}
