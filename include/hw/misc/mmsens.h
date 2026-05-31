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
#ifndef HW_MISC_MMSENS_H
#define HW_MISC_MMSENS_H

#include "qom/object.h"
#include "hw/sysbus.h"
#include "hw/irq.h"
#include "hw/ptimer.h"

#define MM_SENS_IOSIZE (0x400)
#define MM_SENS_REGS_NUM (MM_SENS_IOSIZE / sizeof(uint32_t))

/**
 * QEMU object model
 */
#define TYPE_MM_SENS "mmsens"
OBJECT_DECLARE_SIMPLE_TYPE(MMSensorState, MM_SENS)

/** 
 * Memory Mapped Sensor (MMSENS) state information
 */
struct MMSensorState {
  /*< private >*/
  SysBusDevice parent_obj;
  ptimer_state *ptimer;
  uint8_t sampling_frequency;

  /*< public >*/
  MemoryRegion iomem;
  qemu_irq irq;

  uint32_t regs[MM_SENS_REGS_NUM];
};

#endif /* HW_MISC_MMSENS_H */
