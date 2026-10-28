#include "lane_sensors.h"

enum { BMP_ADDR = 0x77, BMP_ID_REG = 0xd0, BMP_CAL_REG = 0xaa,
       BMP_CTRL = 0xf4, BMP_TEMP = 0x2e, BMP_RESULT = 0xf6 };

static uint16_t be16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] * 256U + p[1]);
}

static int32_t signed16(const uint8_t *p)
{
    uint16_t n = be16(p);
    return n < 32768U ? n : (int32_t)n - 65536;
}

Io bmp_unpack(const uint8_t data[22], BmpCal *cal)
{
    *cal = (BmpCal){be16(data + 8), be16(data + 10), signed16(data + 18),
                    signed16(data + 20)};
    if (cal->ac5 == 0 || cal->ac5 == UINT16_MAX ||
        cal->ac6 == 0 || cal->ac6 == UINT16_MAX)
        return IO_RANGE;
    return IO_OK;
}

static int64_t floor_pow2(int64_t n, uint32_t d)
{
    return n >= 0 ? n / d : -((-n + d - 1) / d);
}

Io bmp_compensate(const BmpCal *cal, uint16_t ut, int16_t *decic)
{
    int64_t x1 = floor_pow2(((int64_t)ut - cal->ac6) * cal->ac5, 32768);
    int64_t div = x1 + cal->md;
    if (!div) return IO_RANGE;
    int64_t x2 = (int64_t)cal->mc * 2048 / div;
    int64_t t = floor_pow2(x1 + x2 + 8, 16);
    if (t < -400 || t > 850) return IO_RANGE;
    *decic = (int16_t)t;
    return IO_OK;
}

Io bmp_open(Bmp *b)
{
    uint8_t calibration[22];
    Io rc = b->bus.read(b->bus.ctx, BMP_ADDR, BMP_ID_REG, &b->id, 1);
    if (rc != IO_OK) return rc;
    if (b->id != 0x55) return IO_ID;
    rc = b->bus.read(b->bus.ctx, BMP_ADDR, BMP_CAL_REG, calibration,
                     sizeof calibration);
    return rc == IO_OK ? bmp_unpack(calibration, &b->cal) : rc;
}

Io bmp_start(const Bmp *b)
{
    return b->bus.write(b->bus.ctx, BMP_ADDR, BMP_CTRL, BMP_TEMP);
}

Io bmp_read_temp(Bmp *b, int16_t *decic)
{
    uint8_t data[2];
    Io rc = b->bus.read(b->bus.ctx, BMP_ADDR, BMP_RESULT, data, sizeof data);
    if (rc != IO_OK) return rc;
    b->ut = be16(data);
    return bmp_compensate(&b->cal, b->ut, decic);
}

Io echo_distance(uint32_t us, int16_t decic, uint16_t *mm)
{
    if (us < 110 || us > 25000 || decic < -400 || decic > 850)
        return IO_RANGE;
    /* c in 0.1 mm/s; divide by two for the round trip. */
    uint32_t c = (uint32_t)(3313000 + 606 * (int32_t)decic);
    *mm = (uint16_t)(((uint64_t)us * c + 10000000) / 20000000);
    return IO_OK;
}

Io adc_threshold(uint16_t raw, uint16_t *mv, uint16_t *mm)
{
    if (raw > 4095) return IO_RANGE;
    *mv = (uint16_t)((raw * 3300U + 2047U) / 4095U);
    *mm = (uint16_t)(300U + (raw * 900U + 2047U) / 4095U);
    return IO_OK;
}

const char *io_name(Io rc)
{
    switch (rc) {
    case IO_OK: return "ok";
    case IO_NACK: return "nack";
    case IO_TIMEOUT: return "timeout";
    case IO_FAULT: return "io";
    case IO_ID: return "id";
    case IO_RANGE: return "range";
    }
    return "unknown";
}
