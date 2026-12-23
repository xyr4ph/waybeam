#ifndef SEI_TIMESTAMP_H
#define SEI_TIMESTAMP_H

#include <stddef.h>
#include <stdint.h>

#define SEI_TIMESTAMP_HEVC_NAL_MAX 64

/** Build a HEVC Annex-B prefix SEI carrying UTC Unix microseconds.
 *  Returns the NAL length, or 0 if the output buffer is too small. */
size_t sei_timestamp_hevc_build(uint64_t utc_us, uint8_t *out, size_t capacity);

/** Insert a timestamp prefix SEI before the first VCL NAL in an Annex-B AU.
 *  Returns 1 if inserted, 0 if no VCL NAL or timestamp is available, -1 on
 *  invalid arguments, overflow, or allocation failure. */
int sei_timestamp_hevc_insert(uint8_t **au, size_t *length, uint64_t utc_us);

#endif
