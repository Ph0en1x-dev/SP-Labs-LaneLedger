#ifndef LANE_SENSORS_H
#define LANE_SENSORS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { IO_OK, IO_NACK, IO_TIMEOUT, IO_FAULT, IO_ID, IO_RANGE } Io;
typedef struct {
    void *ctx;
    Io (*read)(void *, uint8_t addr, uint8_t reg, uint8_t *data, size_t len);
    Io (*write)(void *, uint8_t addr, uint8_t reg, uint8_t value);
} LaneBus;

typedef struct { uint16_t ac5, ac6; int32_t mc, md; } BmpCal;
typedef struct { LaneBus bus; BmpCal cal; uint8_t id; uint16_t ut; } Bmp;
Io bmp_open(Bmp *b);
Io bmp_start(const Bmp *b);
Io bmp_read_temp(Bmp *b, int16_t *decic);
Io bmp_unpack(const uint8_t data[22], BmpCal *cal);
Io bmp_compensate(const BmpCal *cal, uint16_t ut, int16_t *decic);
Io echo_distance(uint32_t us, int16_t decic, uint16_t *mm);
Io adc_threshold(uint16_t raw, uint16_t *mv, uint16_t *mm);
const char *io_name(Io status);
#endif
