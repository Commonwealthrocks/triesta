// ioapic.h
// last updated: 15/12/2026
#pragma once
#include "types.h"
#define IRQ_VEC_BASE 48
#define IRQ_VEC_COUNT 192
typedef void (*irq_handler_fn)(void *ctx);
void ioapic__init(void);
bool is_ioapic_ready(void);
void ioapic__route_irq_ex(u32 gsi, u8 vector, u32 apic_id, bool is_level, bool is_active_low);
void ioapic__route_irq(u8 gsi, u8 vector, u8 apic_id, bool level_low);
void ioapic__mask_irq(u32 gsi);
u8 irq__alloc_vector(void);
u8 irq__alloc_vectors(int count);
u8 irq__alloc_gsi_vector(u32 gsi);
void irq__free_vector(u8 vector);
u8 irq__alloc_msi_vector(void);
bool irq__register(u8 vector, irq_handler_fn fn, void *ctx);
void irq__unregister(u8 vector, irq_handler_fn fn, void *ctx);
u64 irq__fetch_vector_count(u8 vector);
void irq__dispatch(u64 vector);

// end