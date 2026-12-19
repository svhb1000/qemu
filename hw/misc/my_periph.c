/*
 * Simple example memory-mapped peripheral.
 *
 * Register map (offset from base, all registers 32-bit):
 *   0x00..0x3C REG0..REG15  plain read/write storage
 *   0x40       INT_STATUS   R/W1C  bit0 = SW trigger, bit1 = timer expired
 *   0x44       INT_ENABLE   R/W    same bit layout as INT_STATUS
 *   0x48       INT_TRIGGER  W      any write sets INT_STATUS.SW; reads 0
 *   0x4C       TIMER        R/W    down-counter, decrements every 1 us.
 *                                  Writing N > 0 (re)starts it from N;
 *                                  on reaching 0 it stops and sets
 *                                  INT_STATUS.TIMER. Writing 0 stops it
 *                                  without an interrupt.
 *
 * The interrupt line is high while (INT_STATUS & INT_ENABLE) != 0.
 * All registers reset to 0. Only aligned 32-bit accesses are accepted.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qemu/log.h"
#include "qemu/module.h"
#include "hw/core/irq.h"
#include "hw/misc/my_periph.h"
#include "migration/vmstate.h"
#include "trace.h"

static void my_periph_update_irq(MyPeriphState *s)
{
    int level = (s->int_status & s->int_enable) != 0;

    trace_my_periph_irq(s->int_status, s->int_enable, level);
    qemu_set_irq(s->irq, level);
}

/* Called by the ptimer when the countdown reaches zero. */
static void my_periph_timer_expired(void *opaque)
{
    MyPeriphState *s = MY_PERIPH(opaque);

    s->int_status |= MY_PERIPH_INT_TIMER;
    my_periph_update_irq(s);
}

static uint64_t my_periph_read(void *opaque, hwaddr offset, unsigned size)
{
    MyPeriphState *s = MY_PERIPH(opaque);
    uint32_t value;

    if (offset < MY_PERIPH_DATA_END) {
        value = s->regs[offset / MY_PERIPH_REG_SIZE];
    } else {
        switch (offset) {
        case MY_PERIPH_INT_STATUS:
            value = s->int_status;
            break;
        case MY_PERIPH_INT_ENABLE:
            value = s->int_enable;
            break;
        case MY_PERIPH_INT_TRIGGER:
            value = 0;
            break;
        case MY_PERIPH_TIMER:
            value = ptimer_get_count(s->timer);
            break;
        default:
            qemu_log_mask(LOG_GUEST_ERROR,
                          "%s: bad read offset 0x%" HWADDR_PRIx "\n",
                          __func__, offset);
            return 0;
        }
    }

    trace_my_periph_read(offset, value);
    return value;
}

static void my_periph_write(void *opaque, hwaddr offset, uint64_t value,
                            unsigned size)
{
    MyPeriphState *s = MY_PERIPH(opaque);

    trace_my_periph_write(offset, value);

    if (offset < MY_PERIPH_DATA_END) {
        s->regs[offset / MY_PERIPH_REG_SIZE] = value;
        return;
    }

    switch (offset) {
    case MY_PERIPH_INT_STATUS:
        s->int_status &= ~value;            /* write 1 to clear */
        break;
    case MY_PERIPH_INT_ENABLE:
        s->int_enable = value & MY_PERIPH_INT_ALL;
        break;
    case MY_PERIPH_INT_TRIGGER:
        s->int_status |= MY_PERIPH_INT_SW;
        break;
    case MY_PERIPH_TIMER:
        ptimer_transaction_begin(s->timer);
        ptimer_stop(s->timer);
        ptimer_set_count(s->timer, value);
        if (value) {
            ptimer_run(s->timer, 1);        /* one-shot */
        }
        ptimer_transaction_commit(s->timer);
        return;                             /* no IRQ change on write */
    default:
        qemu_log_mask(LOG_GUEST_ERROR,
                      "%s: bad write offset 0x%" HWADDR_PRIx "\n",
                      __func__, offset);
        return;
    }

    my_periph_update_irq(s);
}

static const MemoryRegionOps my_periph_ops = {
    .read = my_periph_read,
    .write = my_periph_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = {
        .min_access_size = 4,
        .max_access_size = 4,
        .unaligned = false,
    },
    .impl = {
        .min_access_size = 4,
        .max_access_size = 4,
    },
};

static void my_periph_reset_hold(Object *obj, ResetType type)
{
    MyPeriphState *s = MY_PERIPH(obj);

    memset(s->regs, 0, sizeof(s->regs));
    s->int_status = 0;
    s->int_enable = 0;

    ptimer_transaction_begin(s->timer);
    ptimer_stop(s->timer);
    ptimer_set_count(s->timer, 0);
    ptimer_transaction_commit(s->timer);

    my_periph_update_irq(s);
}

static void my_periph_init(Object *obj)
{
    MyPeriphState *s = MY_PERIPH(obj);
    SysBusDevice *sbd = SYS_BUS_DEVICE(obj);

    memory_region_init_io(&s->iomem, obj, &my_periph_ops, s,
                          TYPE_MY_PERIPH, MY_PERIPH_MMIO_SIZE);
    sysbus_init_mmio(sbd, &s->iomem);
    sysbus_init_irq(sbd, &s->irq);
}

static void my_periph_realize(DeviceState *dev, Error **errp)
{
    MyPeriphState *s = MY_PERIPH(dev);

    /*
     * NO_COUNTER_ROUND_DOWN: a read returns the real remaining count.
     * TRIGGER_ONLY_ON_DECREMENT: only counting down to 0 fires; setting
     * the count to 0 does not.
     */
    s->timer = ptimer_init(my_periph_timer_expired, s,
                           PTIMER_POLICY_NO_COUNTER_ROUND_DOWN |
                           PTIMER_POLICY_TRIGGER_ONLY_ON_DECREMENT);
    ptimer_transaction_begin(s->timer);
    ptimer_set_freq(s->timer, MY_PERIPH_TIMER_FREQ);
    ptimer_set_limit(s->timer, UINT32_MAX, 0);
    ptimer_transaction_commit(s->timer);
}

static const VMStateDescription vmstate_my_periph = {
    .name = TYPE_MY_PERIPH,
    .version_id = 2,
    .minimum_version_id = 2,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32_ARRAY(regs, MyPeriphState, MY_PERIPH_NUM_REGS),
        VMSTATE_UINT32(int_status, MyPeriphState),
        VMSTATE_UINT32(int_enable, MyPeriphState),
        VMSTATE_PTIMER(timer, MyPeriphState),
        VMSTATE_END_OF_LIST()
    },
};

static void my_periph_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    dc->desc = "Example peripheral with 16 R/W registers, IRQ and timer";
    dc->realize = my_periph_realize;
    dc->vmsd = &vmstate_my_periph;
    rc->phases.hold = my_periph_reset_hold;
}

static const TypeInfo my_periph_types[] = {
    {
        .name          = TYPE_MY_PERIPH,
        .parent        = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(MyPeriphState),
        .instance_init = my_periph_init,
        .class_init    = my_periph_class_init,
    },
};

DEFINE_TYPES(my_periph_types)
