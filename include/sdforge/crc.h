/*
 * SPDX-License-Identifier: GPL-2.0-only
 */
#ifndef SDFORGE_CRC_H
#define SDFORGE_CRC_H

#include <stddef.h>
#include <stdint.h>

#include "sdforge/sdforge.h"

/* 7-bit CRC over the 5 command bytes; frame byte is (crc << 1) | 1. */
uint8_t sf_crc7(const uint8_t *data, size_t len);
uint16_t sf_crc16(const uint8_t *data, size_t len);
uint32_t sf_crc32(const void *data, size_t len);

#endif /* SDFORGE_CRC_H */
