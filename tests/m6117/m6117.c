/*
 * m6117.c - the ALi M6117's configuration registers and watchdog, for QEMU.
 *
 * Made for testing SX-ELKS's Restart (its patches/elks/0021), which
 * restarts through the M6117 chipset's watchdog set to "system reset";
 * SX-Linux keeps it for the restart work. QEMU has no M6117. This models
 * what that kernel used, from the M6117D data sheet (4.1, 4.10):
 *
 *   port 0x22 index, port 0x23 data; writing 0xC5 to index 0x13 unlocks
 *   the registers, 0x00 locks them again (locked: writes are ignored,
 *   reads give 0xFF)
 *   0x39, 0x3A, 0x3B  24-bit count of 30.5 us ticks (byte 0 first)
 *   0x37 bit 6        watchdog runs; bit 7 = 0 reads give the count set
 *   0x38 bits 7-4     what a time out does: 1101 = system reset
 *   0x3C bit 7        a time out has happened (read only)
 *
 *   -device m6117
 *
 * A time out with 0x38 = 1101 resets the whole machine (the registers
 * too), like the real chip; any other choice only sets 0x3C bit 7.
 * M6117_TRACE=1 in the environment prints every register write;
 * M6117_NORESET=1 makes the time out do nothing, to test the kernel's
 * fallback when no reset comes.
 *
 * tests/ch375/build-qemu.sh copies this into QEMU's source next to
 * ch375.c. GPL v2 or later, like QEMU.
 */
#include "qemu/osdep.h"
#include "qemu/timer.h"
#include "hw/isa/isa.h"
#include "sysemu/runstate.h"
#include "sysemu/reset.h"
#include "qom/object.h"

#define TYPE_M6117 "m6117"
OBJECT_DECLARE_SIMPLE_TYPE(M6117State, M6117)

struct M6117State {
    ISADevice parent_obj;
    MemoryRegion io;
    QEMUTimer *timer;
    uint8_t index;
    uint8_t reg[256];
    int trace;
    int noreset;
};

static void m6117_timeout(void *opaque)
{
    M6117State *s = opaque;

    s->reg[0x3c] |= 0x80;
    if (s->trace)
        fprintf(stderr, "m6117: watchdog time out, action %x\n", s->reg[0x38] >> 4);
    if ((s->reg[0x38] >> 4) == 0xd && !s->noreset)
        qemu_system_reset_request(SHUTDOWN_CAUSE_GUEST_RESET);
}

static uint64_t m6117_read(void *opaque, hwaddr addr, unsigned size)
{
    M6117State *s = opaque;

    if (addr == 0)
        return s->index;
    if (s->reg[0x13] != 0xc5)
        return 0xff;
    return s->reg[s->index];
}

static void m6117_write(void *opaque, hwaddr addr, uint64_t val, unsigned size)
{
    M6117State *s = opaque;
    uint8_t old;
    uint32_t count;

    if (addr == 0) {
        s->index = val;
        return;
    }
    if (s->index != 0x13 && s->reg[0x13] != 0xc5)
        return;                         /* locked */
    if (s->trace)
        fprintf(stderr, "m6117: reg %02x = %02x\n", s->index, (unsigned)val);
    if (s->index == 0x3c)
        return;                         /* read only */
    old = s->reg[s->index];
    s->reg[s->index] = val;
    if (s->index == 0x37 && (old ^ val) & 0x40) {
        if (val & 0x40) {
            count = s->reg[0x39] | s->reg[0x3a] << 8 | s->reg[0x3b] << 16;
            timer_mod(s->timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) +
                      (int64_t)count * 30518);
        } else {
            timer_del(s->timer);
        }
    }
}

static const MemoryRegionOps m6117_ops = {
    .read = m6117_read,
    .write = m6117_write,
    .valid.min_access_size = 1,
    .valid.max_access_size = 1,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static void m6117_reset(void *opaque)
{
    M6117State *s = opaque;

    timer_del(s->timer);
    memset(s->reg, 0, sizeof(s->reg));
    s->index = 0;
}

static void m6117_realize(DeviceState *dev, Error **errp)
{
    M6117State *s = M6117(dev);
    ISADevice *d = ISA_DEVICE(dev);
    const char *t = getenv("M6117_TRACE");

    s->trace = t && *t == '1';
    t = getenv("M6117_NORESET");
    s->noreset = t && *t == '1';
    s->timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, m6117_timeout, s);
    qemu_register_reset(m6117_reset, s);
    memory_region_init_io(&s->io, OBJECT(dev), &m6117_ops, s, TYPE_M6117, 2);
    memory_region_add_subregion(isa_address_space_io(d), 0x22, &s->io);
}

static void m6117_class_init(ObjectClass *klass, void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    dc->realize = m6117_realize;
    set_bit(DEVICE_CATEGORY_MISC, dc->categories);
}

static const TypeInfo m6117_info = {
    .name          = TYPE_M6117,
    .parent        = TYPE_ISA_DEVICE,
    .instance_size = sizeof(M6117State),
    .class_init    = m6117_class_init,
};

static void m6117_register_types(void)
{
    type_register_static(&m6117_info);
}

type_init(m6117_register_types)
