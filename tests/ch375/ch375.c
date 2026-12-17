/*
 * ch375.c - a CH375B USB host chip with a USB stick in it, for QEMU.
 *
 * Only for testing the USB stick driver (patches/linux/0005; it came
 * from SX-ELKS, which has the same driver for ELKS): the real chip is on
 * the Book386 at port 0x260, QEMU has nothing like it. This models what the
 * driver and usbinfo use, as WCH's CH375 datasheet describes it: data port
 * at iobase, command port at iobase+1, bit 7 of the command port is the
 * chip's INT# line (0 = an interrupt is waiting, read it with GET_STATUS),
 * and the disk commands that move sectors 64 bytes at a time. The stick is
 * a raw image file.
 *
 *   -device ch375,iobase=0x260,file=stick.img
 *
 * Leave out file= for an empty port (no stick in). CH375_TRACE=1 in the
 * environment prints every command and data byte (not sector data).
 *
 * tests/ch375/build-qemu.sh copies this into QEMU's source and builds a
 * qemu-system-i386 with it. GPL v2 or later, like QEMU.
 */
#include "qemu/osdep.h"
#include "hw/isa/isa.h"
#include "hw/qdev-properties.h"
#include "qapi/error.h"
#include "qom/object.h"

#define TYPE_CH375 "ch375"
OBJECT_DECLARE_SIMPLE_TYPE(CH375State, CH375)

struct CH375State {
    ISADevice parent_obj;
    MemoryRegion io;
    uint32_t iobase;
    char *file;
    int fd;
    uint64_t nsect;

    uint8_t cmd;            /* the command taking data bytes */
    int argn;               /* data bytes it has had */
    uint8_t arg[8];
    uint8_t out[80];        /* bytes for the data port to give */
    int outn, outp;
    uint8_t status;         /* interrupt status, valid when intr */
    bool intr;
    bool host;              /* USB host mode on */
    uint8_t chunk[64];      /* the 64-byte USB buffer */
    int chunkn;
    uint32_t lba;           /* the disk transfer going on */
    int left;               /* sectors still to do */
    uint8_t sect[512];
    int sectp;
};

static void ch_int(CH375State *s, uint8_t st)
{
    s->status = st;
    s->intr = true;
}

static void ch_out(CH375State *s, const uint8_t *b, int n)
{
    memcpy(s->out, b, n);
    s->outn = n;
    s->outp = 0;
}

static void ch_out1(CH375State *s, uint8_t v)
{
    ch_out(s, &v, 1);
}

static bool ch_load(CH375State *s)
{
    if (s->lba >= s->nsect ||
        pread(s->fd, s->sect, 512, (off_t)s->lba * 512) != 512) {
        return false;
    }
    s->sectp = 0;
    return true;
}

/* the next 64 bytes of a read, or the end of it */
static void ch_read_next(CH375State *s)
{
    if (s->sectp >= 512) {
        s->lba++;
        if (--s->left == 0) {
            ch_int(s, 0x14);            /* USB_INT_SUCCESS */
            return;
        }
        if (!ch_load(s)) {
            ch_int(s, 0x1f);            /* USB_INT_DISK_ERR */
            return;
        }
    }
    memcpy(s->chunk, s->sect + s->sectp, 64);
    s->chunkn = 64;
    s->sectp += 64;
    ch_int(s, 0x1d);                    /* USB_INT_DISK_READ */
}

/* a command with all its data bytes */
static void ch_run(CH375State *s)
{
    switch (s->cmd) {
    case 0x06:                          /* CHECK_EXIST */
        ch_out1(s, ~s->arg[0]);
        break;
    case 0x15:                          /* SET_USB_MODE */
        ch_out1(s, 0x51);               /* CMD_RET_SUCCESS */
        s->host = s->arg[0] == 6 || s->arg[0] == 7;
        if (s->arg[0] == 6) {
            ch_int(s, s->fd >= 0 ? 0x15 : 0x16);    /* CONNECT, DISCONNECT */
        }
        break;
    case 0x54:                          /* DISK_READ: LBA, count */
        s->lba = ldl_le_p(s->arg);
        s->left = s->arg[4] ? s->arg[4] : 256;
        if (!ch_load(s)) {
            ch_int(s, 0x1f);
            break;
        }
        ch_read_next(s);
        break;
    case 0x56:                          /* DISK_WRITE: LBA, count */
        s->lba = ldl_le_p(s->arg);
        s->left = s->arg[4] ? s->arg[4] : 256;
        s->sectp = 0;
        ch_int(s, s->lba < s->nsect ? 0x1e : 0x1f);  /* USB_INT_DISK_WRITE */
        break;
    }
}

static int ch_nargs(uint8_t cmd)
{
    switch (cmd) {
    case 0x06: case 0x15: return 1;
    case 0x54: case 0x56: return 5;
    }
    return 0;
}

static void ch_command(CH375State *s, uint8_t c)
{
    if (getenv("CH375_TRACE")) {        /* see every command the driver sends */
        fprintf(stderr, "ch375 cmd %02x status %02x intr %d\n",
                c, s->status, s->intr);
    }
    s->cmd = c;
    s->argn = 0;
    s->outn = s->outp = 0;
    switch (c) {
    case 0x01:                          /* GET_IC_VER: version 55 */
        ch_out1(s, 0x40 | 55);
        break;
    case 0x05:                          /* RESET_ALL */
        s->host = false;
        s->intr = false;
        break;
    case 0x22:                          /* GET_STATUS */
        ch_out1(s, s->status);
        s->intr = false;
        break;
    case 0x28: {                        /* RD_USB_DATA: length, bytes */
        uint8_t b[65];

        b[0] = s->chunkn;
        memcpy(b + 1, s->chunk, s->chunkn);
        ch_out(s, b, s->chunkn + 1);
        break;
    }
    case 0x2b:                          /* WR_USB_DATA7: length, bytes */
        s->chunkn = -1;
        break;
    case 0x51:                          /* DISK_INIT */
        ch_int(s, s->host && s->fd >= 0 ? 0x14 : 0x16);
        break;
    case 0x53: {                        /* DISK_SIZE: last LBA, sector size */
        uint8_t b[8];

        stl_be_p(b, s->nsect - 1);
        stl_be_p(b + 4, 512);
        memcpy(s->chunk, b, 8);
        s->chunkn = 8;
        ch_int(s, s->fd >= 0 ? 0x14 : 0x1f);
        break;
    }
    case 0x55:                          /* DISK_RD_GO */
        ch_read_next(s);
        break;
    case 0x57:                          /* DISK_WR_GO: take the 64 bytes */
        if (s->chunkn > 0) {
            memcpy(s->sect + s->sectp, s->chunk, MIN(s->chunkn, 512 - s->sectp));
            s->sectp += s->chunkn;
        }
        s->chunkn = 0;
        if (s->sectp < 512) {
            ch_int(s, 0x1e);
            break;
        }
        if (pwrite(s->fd, s->sect, 512, (off_t)s->lba * 512) != 512) {
            ch_int(s, 0x1f);
            break;
        }
        s->lba++;
        s->sectp = 0;
        ch_int(s, --s->left ? 0x1e : 0x14);
        break;
    }
}

static void ch_data(CH375State *s, uint8_t v)
{
    if (getenv("CH375_TRACE") && s->cmd != 0x2b) {  /* not sector data */
        fprintf(stderr, "ch375 data %02x\n", v);
    }
    if (s->cmd == 0x2b) {               /* WR_USB_DATA7 */
        if (s->chunkn < 0) {
            s->chunkn = 0;
            s->argn = MIN(v, 64);       /* bytes to come */
        } else if (s->chunkn < s->argn) {
            s->chunk[s->chunkn++] = v;
        }
        return;
    }
    if (s->argn < ch_nargs(s->cmd)) {
        s->arg[s->argn++] = v;
        if (s->argn == ch_nargs(s->cmd)) {
            ch_run(s);
        }
    }
}

static uint64_t ch375_read(void *opaque, hwaddr addr, unsigned size)
{
    CH375State *s = opaque;

    if (addr == 1) {
        return s->intr ? 0x00 : 0x80;   /* INT# is active low */
    }
    if (s->outp < s->outn) {
        return s->out[s->outp++];
    }
    return 0xff;
}

static void ch375_write(void *opaque, hwaddr addr, uint64_t val, unsigned size)
{
    CH375State *s = opaque;

    if (addr == 1) {
        ch_command(s, val);
    } else {
        ch_data(s, val);
    }
}

static const MemoryRegionOps ch375_ops = {
    .read = ch375_read,
    .write = ch375_write,
    .valid.min_access_size = 1,
    .valid.max_access_size = 1,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static void ch375_realize(DeviceState *dev, Error **errp)
{
    CH375State *s = CH375(dev);
    ISADevice *d = ISA_DEVICE(dev);

    s->fd = -1;
    if (s->file && *s->file) {
        s->fd = open(s->file, O_RDWR);
        if (s->fd < 0) {
            error_setg_errno(errp, errno, "ch375: can't open %s", s->file);
            return;
        }
        s->nsect = lseek(s->fd, 0, SEEK_END) / 512;
    }
    memory_region_init_io(&s->io, OBJECT(dev), &ch375_ops, s, TYPE_CH375, 2);
    memory_region_add_subregion(isa_address_space_io(d), s->iobase, &s->io);
}

static Property ch375_properties[] = {
    DEFINE_PROP_UINT32("iobase", CH375State, iobase, 0x260),
    DEFINE_PROP_STRING("file", CH375State, file),
    DEFINE_PROP_END_OF_LIST(),
};

static void ch375_class_init(ObjectClass *klass, void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    dc->realize = ch375_realize;
    device_class_set_props(dc, ch375_properties);
    set_bit(DEVICE_CATEGORY_STORAGE, dc->categories);
}

static const TypeInfo ch375_info = {
    .name          = TYPE_CH375,
    .parent        = TYPE_ISA_DEVICE,
    .instance_size = sizeof(CH375State),
    .class_init    = ch375_class_init,
};

static void ch375_register_types(void)
{
    type_register_static(&ch375_info);
}

type_init(ch375_register_types)
