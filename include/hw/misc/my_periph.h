/*
 * Simple example memory-mapped peripheral: 16 x 32-bit read/write registers,
 * an interrupt with status/enable registers and a 1 MHz down-counter.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_MISC_MY_PERIPH_H
#define HW_MISC_MY_PERIPH_H

#include "hw/core/sysbus.h"
#include "hw/core/ptimer.h"
#include "qom/object.h"

#define TYPE_MY_PERIPH "my-periph"
OBJECT_DECLARE_SIMPLE_TYPE(MyPeriphState, MY_PERIPH)

#define MY_PERIPH_NUM_REGS  16
#define MY_PERIPH_REG_SIZE  4                                /* bytes */

/* Register offsets */
#define MY_PERIPH_DATA_END      (MY_PERIPH_NUM_REGS * MY_PERIPH_REG_SIZE)
#define MY_PERIPH_INT_STATUS    0x40    /* R/W1C */
#define MY_PERIPH_INT_ENABLE    0x44    /* R/W   */
#define MY_PERIPH_INT_TRIGGER   0x48    /* W: any value sets STATUS.SW */
#define MY_PERIPH_TIMER         0x4C    /* R/W: 1 MHz down-counter */
#define MY_PERIPH_MMIO_SIZE     0x50

/* INT_STATUS / INT_ENABLE bits */
#define MY_PERIPH_INT_SW        (1u << 0)   /* software trigger */
#define MY_PERIPH_INT_TIMER     (1u << 1)   /* timer reached zero */
#define MY_PERIPH_INT_ALL       (MY_PERIPH_INT_SW | MY_PERIPH_INT_TIMER)

#define MY_PERIPH_TIMER_FREQ    1000000     /* 1 tick per microsecond */

struct MyPeriphState {
    SysBusDevice parent_obj;

    MemoryRegion iomem;
    qemu_irq irq;
    ptimer_state *timer;

    uint32_t regs[MY_PERIPH_NUM_REGS];
    uint32_t int_status;
    uint32_t int_enable;
};

#endif /* HW_MISC_MY_PERIPH_H */
