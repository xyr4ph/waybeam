#include "star6e_hevc_rtp.h"

#include "hevc_rtp.h"
#include "sei_timestamp.h"
#include "timing.h"

#include <stdio.h>
#include <string.h>

static int star6e_hevc_rtp_write(const uint8_t *header, size_t header_len,
	const uint8_t *payload1, size_t payload1_len,
	const uint8_t *payload2, size_t payload2_len, void *opaque)
{
	return star6e_output_send_rtp_parts(opaque, header, header_len,
		payload1, payload1_len, payload2, payload2_len);
}

size_t star6e_hevc_rtp_send_frame(const MI_VENC_Stream_t *stream,
	Star6eOutput *output, RtpPacketizerState *rtp,
	uint32_t frame_ticks, H26xParamSets *params, size_t max_payload,
	Star6eHevcRtpStats *stats)
{
	size_t total_bytes = 0;
	uint8_t sei[SEI_TIMESTAMP_HEVC_NAL_MAX];
	size_t sei_len = 0;
	uint64_t capture_us;
	int sei_sent = 0;

	if (!stream || !output || !rtp)
		return 0;
	
	if (stream->count > 0 && stream->packet)
	{
		sei_len = sei_timestamp_hevc_build(
			wb_monotonic_to_utc_us(
				(uint64_t)stream->packet[0].timestamp
			),
			sei,
			sizeof(sei)
		);
	}

	if (max_payload > RTP_BUFFER_MAX)
		max_payload = RTP_BUFFER_MAX;

	for (unsigned int i = 0; i < stream->count; ++i) {
		const MI_VENC_Pack_t *pack = &stream->packet[i];
		unsigned int nal_count = (pack->packNum > 0) ?
			(unsigned int)pack->packNum : 1;

		if (!pack->data)
			continue;

		for (unsigned int k = 0; k < nal_count; ++k) {
			const uint8_t *data = NULL;
			size_t length = 0;
			unsigned int nal_type;
			int last_nal;

			if (pack->packNum > 0) {
				MI_U32 offset = pack->packetInfo[k].offset;
				MI_U32 len = pack->packetInfo[k].length;

				if (len == 0 || offset >= pack->length ||
				    len > (pack->length - offset)) {
					continue;
				}
				data = pack->data + offset;
				length = len;
			} else {
				if (pack->length <= pack->offset)
					continue;
				data = pack->data + pack->offset;
				length = pack->length - pack->offset;
			}

			if (!data || length == 0)
				continue;
			nal_type = pack->packNum > 0
				? (unsigned int)pack->packetInfo[k].packType.h265Nalu
				: (unsigned int)pack->naluType.h265Nalu;

			if (!sei_sent && sei_len && nal_type < 32)
			{
				size_t sent = hevc_rtp_send_annexb(
					sei, sei_len, params, rtp,
					star6e_hevc_rtp_write, output,
					0, max_payload, stats
				);

				if (!sent)
				{
					fprintf(stderr,
						"[star6e] failed to send "
						"timestamp SEI; dropping frame remainder\n"
					);

					rtp->timestamp += frame_ticks;
					return total_bytes;
				}
				
				total_bytes += sent;
				sei_sent = 1;
			}

			last_nal = (i == stream->count - 1) &&
				((pack->packNum > 0 && k == nal_count - 1) ||
				 (pack->packNum == 0));
			total_bytes += hevc_rtp_send_annexb(data, length, params,
				rtp, star6e_hevc_rtp_write, output, last_nal, max_payload,
				stats);
		}
	}

	rtp->timestamp += frame_ticks;
	return total_bytes;
}
