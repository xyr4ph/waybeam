#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "h26x_util.h"
#include "sei_timestamp.h"
#include "test_helpers.h"
#include "timing.h"

static int test_sei_timestamp_zero_capture_pts(void)
{
	int failures = 0;

	CHECK("sei_timestamp_zero_capture_pts_unavailable",
		wb_monotonic_to_utc_us(0) == 0);
	return failures;
}

static int test_sei_timestamp_build(void)
{
	int failures = 0;
	const uint8_t expected_uuid[16] = {
		0x7e, 0x27, 0xb5, 0x29, 0x76, 0x95, 0x5e, 0x70,
		0xb6, 0xec, 0xd5, 0x50, 0x68, 0x46, 0x70, 0x57
	};
	const uint64_t timestamp = 0x0102030405060708ULL;
	uint8_t nal[SEI_TIMESTAMP_HEVC_NAL_MAX];
	size_t len = sei_timestamp_hevc_build(timestamp, nal, sizeof(nal));

	CHECK("sei_timestamp_build_length", len == 33);
	CHECK("sei_timestamp_start_code",
		len >= 6 && memcmp(nal, "\x00\x00\x00\x01", 4) == 0);
	CHECK("sei_timestamp_prefix_sei_header",
		len >= 6 && nal[4] == 0x4e && nal[5] == 0x01);
	CHECK("sei_timestamp_payload_type_and_size",
		len >= 8 && nal[6] == 0x05 && nal[7] == 24);
	CHECK("sei_timestamp_uuid",
		len >= 24 && memcmp(nal + 8, expected_uuid,
			sizeof(expected_uuid)) == 0);
	CHECK("sei_timestamp_big_endian_payload",
		len >= 33 && memcmp(nal + 24,
			"\x01\x02\x03\x04\x05\x06\x07\x08\x80", 9) == 0);
	CHECK("sei_timestamp_zero_suppressed",
		sei_timestamp_hevc_build(0, nal, sizeof(nal)) == 0);
	CHECK("sei_timestamp_small_buffer",
		sei_timestamp_hevc_build(timestamp, nal, 6) == 0);
	return failures;
}

static int test_sei_timestamp_emulation_prevention(void)
{
	int failures = 0;
	const uint8_t expected_timestamp[8] = {
		0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00
	};
	uint8_t nal[SEI_TIMESTAMP_HEVC_NAL_MAX];
	uint8_t rbsp[27];
	size_t len = sei_timestamp_hevc_build(0x0000000000010000ULL,
		nal, sizeof(nal));
	size_t src = 6;
	size_t dst = 0;
	unsigned int zero_run = 0;

	while (src < len && dst < sizeof(rbsp)) {
		if (zero_run >= 2 && nal[src] == 0x03) {
			src++;
			zero_run = 0;
			continue;
		}
		rbsp[dst] = nal[src++];
		zero_run = rbsp[dst] == 0 ? zero_run + 1 : 0;
		dst++;
	}

	CHECK("sei_timestamp_escaped_rbsp_length",
		len > 33 && dst == sizeof(rbsp));
	CHECK("sei_timestamp_escaped_payload",
		dst == sizeof(rbsp) &&
		memcmp(rbsp + 18, expected_timestamp,
			sizeof(expected_timestamp)) == 0);
	CHECK("sei_timestamp_escaped_trailing_bits",
		dst == sizeof(rbsp) && rbsp[26] == 0x80);
	return failures;
}

static int test_sei_timestamp_insert(void)
{
	int failures = 0;
	uint8_t *au = malloc(16);
	size_t length = 16;
	size_t cursor = 0;
	const uint8_t *nal = NULL;
	size_t nal_len = 0;
	unsigned int types[3] = {0, 0, 0};
	unsigned int count = 0;
	int inserted;

	if (!au)
		return 1;
	memcpy(au, (const uint8_t[]){
		0x00, 0x00, 0x00, 0x01, 0x40, 0x01, 0xaa,
		0x00, 0x00, 0x01, 0x26, 0x01, 0xbb, 0xcc, 0xdd, 0xee
	}, length);

	inserted = sei_timestamp_hevc_insert(&au, &length,
		0x0102030405060708ULL);
	CHECK("sei_timestamp_insert_success", inserted == 1);
	while (count < 3 && h26x_util_annexb_next(au, length, &cursor,
		&nal, &nal_len)) {
		types[count++] = h26x_util_hevc_nalu_type(nal, nal_len);
	}
	CHECK("sei_timestamp_insert_nal_order",
		count == 3 && types[0] == 32 && types[1] == 39 &&
		types[2] == 19);
	CHECK("sei_timestamp_inserted_exact_bytes",
		length == 16 + 33);
	free(au);

	{
		uint8_t *no_vcl = malloc(7);
		size_t no_vcl_len = 7;

		if (!no_vcl)
			return failures + 1;
		memcpy(no_vcl, (const uint8_t[]){
			0x00, 0x00, 0x01, 0x40, 0x01, 0xaa, 0xbb
		}, no_vcl_len);
		CHECK("sei_timestamp_no_vcl",
			sei_timestamp_hevc_insert(&no_vcl, &no_vcl_len,
				0x0102030405060708ULL) == 0 &&
			no_vcl_len == 7);
		free(no_vcl);
	}
	CHECK("sei_timestamp_insert_invalid_args",
		sei_timestamp_hevc_insert(NULL, &length, 1) == -1);
	return failures;
}

int test_sei_timestamp(void)
{
	int failures = 0;

	failures += test_sei_timestamp_zero_capture_pts();
	failures += test_sei_timestamp_build();
	failures += test_sei_timestamp_emulation_prevention();
	failures += test_sei_timestamp_insert();
	return failures;
}
