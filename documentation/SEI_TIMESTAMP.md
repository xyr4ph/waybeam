# HEVC Capture Timestamp SEI

Waybeam adds one H.265 prefix SEI to each output access unit that has a usable
capture timestamp. It is included in RTP, frame-SHM, and recorded bitstreams
(raw HEVC and MPEG-TS). The SEI is inserted before the first VCL NAL; it does
not modify the encoded picture.

## Payload

The NAL is HEVC `PREFIX_SEI_NUT` (type 39), with a `user_data_unregistered`
message (`payload_type = 5`). Its 24-byte payload is:

| Offset | Size | Value |
|---|---:|---|
| 0 | 16 | UUID: `7e27b529-7695-5e70-b6ec-d55068467057` |
| 16 | 8 | UTC Unix timestamp in microseconds, unsigned big-endian |

The RBSP ends with `rbsp_trailing_bits`; emulation-prevention bytes are added
as required. The timestamp uses the same UTC microsecond representation as the
legacy RTP header extension in the `waybeam_venc` reference fork.

## Timestamp source and availability

Star6E and Maruko use the encoder's capture PTS, interpreted as
`CLOCK_MONOTONIC` microseconds. CV610 first maps the encoder PTS to
`CLOCK_MONOTONIC`, then applies the same monotonic-to-UTC conversion. The
conversion samples `CLOCK_REALTIME` and `CLOCK_MONOTONIC` for each frame, so
the UTC value follows host clock corrections.

When the capture PTS is zero, in the future relative to the monotonic clock,
or cannot be converted, Waybeam omits the SEI for that access unit rather than
substituting encode or send time. Consumers that do not use this metadata can
ignore the unregistered SEI.

This is a bitstream NAL, not an RTP header extension. All RTP packets for the
access unit retain their normal RTP timestamp; the injected SEI packet is
included in the sidecar's `seq_count`.
