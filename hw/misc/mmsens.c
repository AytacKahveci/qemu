/*
 * Memory Mapped Sensor (MMSENS) definitions
 *
 * Copyright (c) 2016 Imagination Technologies
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, see <http://www.gnu.org/licenses/>.
 */
#include "hw/misc/mmsens.h"
#include "hw/ptimer.h"
#include "hw/registerfields.h"
#include "hw/sysbus.h"
#include "migration/vmstate.h"
#include "qemu/log.h"
#include "qemu/osdep.h"
#include "trace/trace-hw_misc.h"

REG32(CTRL, 0x00)
FIELD(CTRL, EN, 0, 1)   /* component enable */
FIELD(CTRL, IEN, 1, 1)  /* interrupt enable */
FIELD(CTRL, FREQ, 2, 1) /* sampling frequency setting */

REG32(STATUS, 0x04)
FIELD(STATUS, INITW, 0, 1) /* initial value warning */
FIELD(STATUS, IFG, 1, 1)   /* interrupt flag */

REG32(INITVAL, 0x08)
FIELD(INITVAL, VALUE, 0, 16) /* initial counter value */

REG32(DATA, 0x0C)
FIELD(DATA, SAMPLE, 0, 16) /* current value */

#define REG_INDEX(offset) (offset / sizeof(uint32_t))

#define DATA_UPDATE_NORMAL_FREQ (1)
#define DATA_UPDATE_FAST_FREQ (2)

#define FREQ_NORMAL (0)
#define FREQ_FAST (1)

static void mmsens_irq_update(const MMSensorState *s)
{
    bool pending = s->regs[R_CTRL] & s->regs[R_STATUS]
                   & R_CTRL_IEN_MASK & R_STATUS_IFG_MASK;

    trace_mmsens_irq_update(pending);

    qemu_set_irq(s->irq, pending);
}

static void mmsens_update_data(void *opaque)
{
    MMSensorState *s = (MMSensorState *)opaque;

    s->regs[R_DATA] = s->regs[R_DATA] + 1;
    if ((s->regs[R_DATA] & 0x000fu) > 0x0009u) {
        s->regs[R_DATA] += 0x0006u;
        if ((s->regs[R_DATA] & 0x00f0u) > 0x0090u) {
            s->regs[R_DATA] += 0x0060u;
            if ((s->regs[R_DATA] & 0x0f00u) > 0x0900u) {
                s->regs[R_DATA] += 0x0600u;
                if ((s->regs[R_DATA] & 0xf000u) > 0x9000u) {
                    s->regs[R_DATA] += 0x6000u;
                }
            }
        }
    }

    s->regs[R_STATUS] |= R_STATUS_IFG_MASK;
    mmsens_irq_update(s);
}

/*
 * Reset registers and variables
 */
static void mm_sens_reset_enter(Object *obj, ResetType type)
{
    MMSensorState *s = MM_SENS(obj);

    memset(s->regs, 0, MM_SENS_IOSIZE);
    s->sampling_frequency = FREQ_NORMAL;
}

/**
 * CTRL register update
 */
static void r_ctrl_prewrite(MMSensorState *s, uint64_t val)
{
    uint8_t new_freq = (val & R_CTRL_FREQ_MASK) >> R_CTRL_FREQ_SHIFT;

    trace_mmsens_ctrl_postwrite(val);

    ptimer_transaction_begin(s->ptimer);

    if (new_freq != s->sampling_frequency) {
        s->sampling_frequency = new_freq;

        if (s->sampling_frequency == FREQ_FAST) {
            ptimer_set_freq(s->ptimer, DATA_UPDATE_FAST_FREQ);
        } else if (s->sampling_frequency == FREQ_NORMAL) {
            ptimer_set_freq(s->ptimer, DATA_UPDATE_NORMAL_FREQ);
        } else {
            trace_mmsens_unknown_freq(s->sampling_frequency);
        }
    }

    if (val & R_CTRL_EN_MASK) {
        if (!(s->regs[R_CTRL] & R_CTRL_EN_MASK)) {
            /* Start timer */
            ptimer_run(s->ptimer, 0);

            if (s->regs[R_STATUS] & R_STATUS_INITW_MASK) {
                s->regs[R_DATA] = 0;
            } else {
                s->regs[R_DATA] = s->regs[R_INITVAL];
            }
        }

        if (val & R_CTRL_IEN_MASK) {
            mmsens_irq_update(s);
        }
    } else {
        ptimer_stop(s->ptimer);
    }

    ptimer_transaction_commit(s->ptimer);
}

static void r_initval_prewrite(MMSensorState *s, uint64_t val)
{
    uint8_t is_wrong = 0;
    uint32_t bcd_val = val;

    while (bcd_val > 0) {
        if ((bcd_val & 0x0Fu) > 9) {
            is_wrong = 1;
            break;
        }
        bcd_val >>= 4;
    }

    trace_mmsens_initval_postwrite(val, is_wrong);

    s->regs[R_STATUS] &= ~R_STATUS_INITW_MASK;
    s->regs[R_STATUS] |= is_wrong << R_STATUS_INITW_SHIFT;
}

static uint64_t mmsens_read(void *opaque, hwaddr offset, unsigned size)
{
    const MMSensorState *s = (MMSensorState *)opaque;
    uint32_t idx = REG_INDEX(offset);

    switch (offset) {
    case A_CTRL:
    case A_STATUS:
    case A_INITVAL:
    case A_DATA:
        break;
    case 0x010 ... MM_SENS_IOSIZE:
        qemu_log_mask(LOG_GUEST_ERROR, "%s: out of bounds offset 0x%04x\n",
                      __func__, (uint32_t)offset);
        return 0;
    default:
        qemu_log_mask(LOG_UNIMP, "%s: unimplemented read offset 0x%04x\n",
                      __func__, (uint32_t)offset);
        return 0;
    }

    return s->regs[idx];
}

static void mmsens_write(void *opaque, hwaddr offset, uint64_t val,
                         unsigned size) {
    MMSensorState *s = (MMSensorState *)opaque;
    uint32_t idx = REG_INDEX(offset);

    switch (offset) {
    case A_CTRL:
        r_ctrl_prewrite(s, val);
        break;
    case A_STATUS:
        trace_mmsens_status_postwrite(val);
        s->regs[idx] = val;
        mmsens_irq_update(s);
        break;
    case A_INITVAL:
        r_initval_prewrite(s, val);
        break;
    case A_DATA:
        /* Data is read only */
        return;
    case 0x010 ... MM_SENS_IOSIZE:
        qemu_log_mask(LOG_GUEST_ERROR, "%s: out of bounds offset 0x%04x\n",
                    __func__, (uint32_t)offset);
        break;
    default:
        qemu_log_mask(LOG_UNIMP, "%s: unimplemented write offset 0x%04x\n",
                    __func__, (uint32_t)offset);
        break;
    }
    s->regs[idx] = val;
};

static const MemoryRegionOps mmsens_ops = {
    .read = mmsens_read,
    .write = mmsens_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = {
            .min_access_size = 4,
            .max_access_size = 4,
        },
    .impl.min_access_size = 4,
};

static const VMStateDescription vmstate_mm_sens = {
    .name = "mm_sens_cmd",
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (VMStateField[]){
        VMSTATE_UINT8(sampling_frequency, MMSensorState),
        VMSTATE_UINT32_ARRAY(regs, MMSensorState, MM_SENS_REGS_NUM),
        VMSTATE_PTIMER(ptimer, MMSensorState), VMSTATE_END_OF_LIST()}
};

static void mmsens_init(Object *obj)
{
    SysBusDevice *sbd = SYS_BUS_DEVICE(obj);
    MMSensorState *s = MM_SENS(obj);

    sysbus_init_irq(sbd, &s->irq);

    memory_region_init_io(&s->iomem, obj, &mmsens_ops, s, TYPE_MM_SENS,
                            MM_SENS_IOSIZE);

    sysbus_init_mmio(sbd, &s->iomem);

    s->ptimer =
        ptimer_init(mmsens_update_data, s, PTIMER_POLICY_CONTINUOUS_TRIGGER);
    ptimer_transaction_begin(s->ptimer);
    ptimer_set_freq(s->ptimer, DATA_UPDATE_NORMAL_FREQ);
    ptimer_transaction_commit(s->ptimer);
}

static void mm_sens_class_init(ObjectClass *klass, void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    rc->phases.enter = mm_sens_reset_enter;
    dc->vmsd = &vmstate_mm_sens;
}

static const TypeInfo mmsens_info = {
    .name = TYPE_MM_SENS,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(MMSensorState),
    .instance_init = mmsens_init,
    .class_init = mm_sens_class_init,
};

static void mmsens_register_types(void) { type_register_static(&mmsens_info); }

type_init(mmsens_register_types)
