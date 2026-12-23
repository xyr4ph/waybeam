#include "maruko_ts_recorder.h"
#include "maruko_video.h"
#include "sei_timestamp.h"
#include "ts_mux.h"
#include "timing.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

int maruko_ts_recorder_write_stream(Star6eTsRecorderState *state,
	const i6c_venc_strm *stream)
{
	static int incomplete_warned;
	uint8_t nal_buf[512 * 1024 + SEI_TIMESTAMP_HEVC_NAL_MAX];
		/* 512KB plus the timestamp SEI — supports ~50 Mbps IDR */
	size_t nal_len = 0;
	uint8_t sei[SEI_TIMESTAMP_HEVC_NAL_MAX];
	size_t sei_len = 0;
	int sei_inserted = 0;
	int is_idr = 0;
	struct timespec now;
	uint64_t pts;
	uint64_t capture_us;

	if (!state || state->fd < 0 || !stream || !stream->packet)
		return 0;
	if (!maruko_video_stream_packet_info_complete(stream)) {
		if (!incomplete_warned) {
			incomplete_warned = 1;
			fprintf(stderr,
				"[maruko_ts] incomplete packetInfo table; "
				"dropping whole access unit\n");
		}
		return 0;
	}
	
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

	for (unsigned int i = 0; i < stream->count; ++i) {
		const i6c_venc_pack *pack = &stream->packet[i];
		if (!pack->data)
			continue;

		if (pack->packNum > 0) {
			unsigned int nal_count = (unsigned int)pack->packNum;

			for (unsigned int k = 0; k < nal_count; ++k) {
				unsigned int off = pack->packetInfo[k].offset;
				unsigned int len = pack->packetInfo[k].length;

				if (len == 0 || off >= pack->length ||
				    len > (pack->length - off))
					continue;

				/* IRAP only.  This value also becomes the TS
				 * random_access_indicator, so widening it to
				 * parameter-set boundaries would change the
				 * wire format.  Rotation does not need it to:
				 * write_video() scans the flattened access unit
				 * for cut points itself. */
				unsigned int nalu = (unsigned int)
					pack->packetInfo[k].packType.h265Nalu;
				if (nalu == 19 || nalu == 20)
					is_idr = 1;
				
				if (!sei_inserted && sei_len && nalu < 32)
				{
					if (nal_len + sei_len + len > sizeof(nal_buf))
					{
						fprintf(stderr,
							"[maruko_ts] frame too large "
							"with timestamp SEI; dropping access unit\n"
						);
						
						return 0;
					}

					memcpy(nal_buf + nal_len, sei, sei_len);
					nal_len += sei_len;
					sei_inserted = 1;
				}

				if (nal_len + len > sizeof(nal_buf)) {
					fprintf(stderr,
						"[maruko_ts] frame too large "
						"(%zu + %u > %zu), access unit dropped\n",
						nal_len, len, sizeof(nal_buf));
					return 0;
				}
				memcpy(nal_buf + nal_len,
					pack->data + off, len);
				nal_len += len;
			}
		} else {
			if (pack->length <= pack->offset)
				continue;
			unsigned int len = pack->length - pack->offset;
			
			if (!sei_inserted && sei_len && pack->naluType.h265Nalu < 32)
			{
				if (nal_len + sei_len + len > sizeof(nal_buf))
				{
					fprintf(stderr,
						"[maruko_ts] frame too large "
						"with timestamp SEI; dropping access unit\n"
					);
					
					return 0;
				}
				
				memcpy(nal_buf + nal_len, sei, sei_len);
				nal_len += sei_len;
				sei_inserted = 1;
			}
			if (nal_len + len > sizeof(nal_buf)) {
				fprintf(stderr,
					"[maruko_ts] frame too large "
					"(%zu + %u > %zu), access unit dropped\n",
					nal_len, len, sizeof(nal_buf));
				return 0;
			}
			memcpy(nal_buf + nal_len,
				pack->data + pack->offset, len);
			nal_len += len;
		}
	}

	if (nal_len == 0)
		return 0;

	clock_gettime(CLOCK_MONOTONIC, &now);
	pts = ts_mux_timespec_to_pts((uint32_t)now.tv_sec,
		(uint32_t)now.tv_nsec);

	return star6e_ts_recorder_write_video(state, nal_buf, nal_len, pts,
		is_idr);
}
