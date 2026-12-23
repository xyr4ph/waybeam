#include "sei_timestamp.h"

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "h26x_util.h"

static const uint8_t g_sei_timestamp_uuid[16] ={
	0x7e, 0x27, 0xb5, 0x29, 0x76, 0x95, 0x5e, 0x70,
	0xb6, 0xec, 0xd5, 0x50, 0x68, 0x46, 0x70, 0x57
};

static size_t sei_timestamp_find_first_vcl(const uint8_t *data, size_t length)
{
	size_t pos = 0;

	while (pos + 3 <= length)
	{
		size_t start_code_len;
		size_t nal_offset;
		uint8_t nal_type;

		if (data[pos] != 0 || data[pos + 1] != 0)
		{
			pos++;
			continue;
		}
		
		if (data[pos + 2] == 1)
		{
			start_code_len = 3;
		}
		else if (pos + 4 <= length && data[pos + 2] == 0 && data[pos + 3] == 1)
		{
			start_code_len = 4;
		}
		else
		{
			pos++;
			continue;
		}

		nal_offset = pos + start_code_len;
		if (nal_offset + 1 >= length)
			return length;
		
		nal_type = h26x_util_hevc_nalu_type(data + nal_offset, length - nal_offset);
		
		if (nal_type < 32)
			return pos;
		
		pos = nal_offset + 2;
	}

	return length;
}

size_t sei_timestamp_hevc_build(uint64_t utc_us, uint8_t *out, size_t capacity)
{
	uint8_t rbsp[27];
	size_t rbsp_len = 0;
	size_t written = 0;
	size_t i;
	unsigned int zero_run = 0;

	if (!utc_us || !out || capacity < 6)
		return 0;

	out[written++] = 0x00;
	out[written++] = 0x00;
	out[written++] = 0x00;
	out[written++] = 0x01;
	out[written++] = 0x4e;
	out[written++] = 0x01;

	rbsp[rbsp_len++] = 0x05;
	rbsp[rbsp_len++] = 24;
	memcpy(
		rbsp + rbsp_len,
		g_sei_timestamp_uuid,
		sizeof(g_sei_timestamp_uuid)
	);

	rbsp_len += sizeof(g_sei_timestamp_uuid);
	
	for (i = 0; i < 8; ++i)
		rbsp[rbsp_len++] = (uint8_t)(utc_us >> (56 - i * 8));
	
	rbsp[rbsp_len++] = 0x80;

	for (i = 0; i < rbsp_len; ++i)
	{
		if (zero_run >= 2 && rbsp[i] <= 0x03)
		{
			if (written >= capacity)
				return 0;
		
			out[written++] = 0x03;
			zero_run = 0;
		}
		
		if (written >= capacity)
			return 0;
		
		out[written++] = rbsp[i];
		zero_run = rbsp[i] == 0 ? zero_run + 1 : 0;
	}

	return written;
}

int sei_timestamp_hevc_insert(uint8_t **au, size_t *length, uint64_t utc_us)
{
	uint8_t sei[SEI_TIMESTAMP_HEVC_NAL_MAX];
	uint8_t *resized;
	size_t sei_len;
	size_t insert_at;

	if (!au || !*au || !length)
		return -1;
	
	if (!utc_us)
		return 0;

	sei_len = sei_timestamp_hevc_build(utc_us, sei, sizeof(sei));
	
	if (!sei_len)
	{
		errno = EINVAL;
		return -1;
	}
	
	insert_at = sei_timestamp_find_first_vcl(*au, *length);
	if (insert_at == *length)
		return 0;
	
	if (*length > SIZE_MAX - sei_len)
	{
		errno = EOVERFLOW;
		return -1;
	}

	resized = realloc(*au, *length + sei_len);
	if (!resized)
		return -1;
	
	memmove(resized + insert_at + sei_len, resized + insert_at, *length - insert_at);
	memcpy(resized + insert_at, sei, sei_len);
	
	*au = resized;
	*length += sei_len;
	
	return 1;
}
