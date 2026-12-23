#!/usr/bin/env python3

import socket
import struct
import signal
import sys
import time
import threading
from collections import deque
from datetime import datetime, timezone

import matplotlib.pyplot as plt
import matplotlib.animation as animation

# ── Configuration ─────────────────────────────────────────────────────────────
LISTEN       = ("0.0.0.0",   5600)
FORWARD      = ("127.0.0.1", 5601)
PROFILE_ID   = 0xABAC

SAMPLE_EVERY = 100   # record one plot point every N ext-timestamped packets
WINDOW       = 30    # rolling-average width in samples

# Latency sanity bounds — samples outside this range are silently discarded.
# The lower bound catches camera-reboot artifacts (e.g. −15 000 000 µs).
# Adjust the upper bound if your network genuinely has > 5 s one-way delay.
MIN_LATENCY_US = 0           # µs — drop negative / impossible values
MAX_LATENCY_US = 5_000_000   # µs — drop anything > 5 s (hard reboot artifact)

_SO_TIMESTAMPNS  = getattr(socket, 'SO_TIMESTAMPNS',  35)
_SCM_TIMESTAMPNS = getattr(socket, 'SCM_TIMESTAMPNS', 35)


_TIMESPEC_FMT  = '@ll'
_TIMESPEC_SIZE = struct.calcsize(_TIMESPEC_FMT)
_ANC_BUFSIZE   = socket.CMSG_SPACE(_TIMESPEC_SIZE)

# ── Helpers ───────────────────────────────────────────────────────────────────
def us_to_iso(ts_us: int) -> str:
    """Microseconds-since-epoch → ISO 8601 string (UTC)."""
    return datetime.fromtimestamp(ts_us / 1_000_000, tz=timezone.utc).isoformat(timespec='milliseconds')

def _kernel_ts_us(ancdata) -> int | None:
    """
    Extract the SO_TIMESTAMPNS kernel receive timestamp from recvmsg ancdata.
    Returns microseconds since UNIX epoch, or None if the CMSG is absent.
    The CMSG is absent only if SO_TIMESTAMPNS wasn't set or the kernel is very
    unusual; in that case the caller falls back to time.time_ns().
    """
    for cmsg_level, cmsg_type, cmsg_data in ancdata:
        if cmsg_level == socket.SOL_SOCKET and cmsg_type == _SCM_TIMESTAMPNS:
            if len(cmsg_data) >= _TIMESPEC_SIZE:
                sec, nsec = struct.unpack_from(_TIMESPEC_FMT, cmsg_data)
                return sec * 1_000_000 + nsec // 1000
    return None

# ── Sockets ───────────────────────────────────────────────────────────────────
tx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
rx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
# Set SO_TIMESTAMPNS before bind so the very first received packet already
# carries a kernel timestamp.
rx.setsockopt(socket.SOL_SOCKET, _SO_TIMESTAMPNS, 1)
rx.bind(LISTEN)

def _shutdown(*_):
    sys.exit(0)

signal.signal(signal.SIGINT,  _shutdown)
signal.signal(signal.SIGTERM, _shutdown)

# ── Plot data shared between threads ──────────────────────────────────────────
_lock   = threading.Lock()
_t_s    = deque()   # elapsed seconds since first sample
_lat_ms = deque()   # per-sample latency (ms)
_avg_ms = deque()   # cumulative average latency (ms)
_win_ms = deque()   # rolling-window average (ms)

_start_us = None    # set on first valid ext-timestamped packet

# ── Receiver / proxy thread ───────────────────────────────────────────────────
def receiver():
    global _start_us

    pkt_count    = 0
    total_lat_us = 0
    ts_fallbacks = 0   # count how often kernel ts was absent (for diagnostics)

    while True:
        # recvmsg allocates room for one SCM_TIMESTAMPNS CMSG in ancdata.
        data, ancdata, _flags, _addr = rx.recvmsg(2048, _ANC_BUFSIZE)

        if len(data) < 12:
            continue

        # ── Receive timestamp ─────────────────────────────────────────────────
        # Prefer the kernel timestamp (set at NIC/socket layer, before the
        # process was even scheduled).  Fall back to userspace time_ns() only
        # if the CMSG is genuinely absent — log it once so the operator knows.
        now_us = _kernel_ts_us(ancdata)
        if now_us is None:
            now_us = time.time_ns() // 1000
            ts_fallbacks += 1
            if ts_fallbacks == 1:
                print("[WARN] SO_TIMESTAMPNS CMSG absent — falling back to "
                      "time.time_ns(). Latency measurements will include "
                      "scheduler jitter.", flush=True)

        # ── RTP header parse ──────────────────────────────────────────────────
        byte0 = data[0]
        if (byte0 >> 6) & 0x03 != 2:   # version must be 2
            continue

        extension_bit = (byte0 >> 4) & 0x01
        cc            =  byte0       & 0x0F
        seq_no        = struct.unpack(">H", data[2:4])[0]
        rtp_ts        = struct.unpack(">I", data[4:8])[0]
        offset        = 12 + cc * 4    # byte index immediately after CSRCs

        # ── Extension parse & latency measurement ────────────────────────────
        if extension_bit and len(data) >= offset + 4:
            profile_id   = struct.unpack(">H", data[offset:offset + 2])[0]
            ext_words    = struct.unpack(">H", data[offset + 2:offset + 4])[0]
            ext_body_len = ext_words * 4

            if (profile_id == PROFILE_ID
                    and ext_body_len == 8
                    and len(data) >= offset + 4 + ext_body_len):

                ts_cam_us  = struct.unpack(">Q", data[offset + 4:offset + 12])[0]
                latency_us = now_us - ts_cam_us

                # ── Sanity-check: discard bogus values (e.g. camera reboot) ──
                if not (MIN_LATENCY_US <= latency_us <= MAX_LATENCY_US):
                    print(f"[SKIP] seq={seq_no} latency {latency_us:,} µs "
                          f"outside [{MIN_LATENCY_US:,}, {MAX_LATENCY_US:,}] — "
                          f"discarded", flush=True)
                    # Still forward the packet; just don't corrupt the stats.
                    offset += 4 + ext_body_len
                    tx.sendto(data if not (extension_bit or cc) else
                              bytes(bytearray([0x80, data[1],
                                               *struct.pack(">H", seq_no),
                                               *struct.pack(">I", rtp_ts),
                                               *data[8:12]])) + data[offset:],
                              FORWARD)
                    continue

                total_lat_us += latency_us
                pkt_count    += 1
                avg_lat_us   = total_lat_us // pkt_count

                if _start_us is None:
                    _start_us = now_us

                # ── Record sample for plot ────────────────────────────
                if pkt_count % SAMPLE_EVERY == 0:
                    t_sec  = (now_us - _start_us) / 1_000_000
                    lat_ms = latency_us / 1_000
                    av_ms  = avg_lat_us / 1_000
                    with _lock:
                        _t_s.append(t_sec)
                        _lat_ms.append(lat_ms)
                        _avg_ms.append(av_ms)
                        tail = list(_lat_ms)[-WINDOW:]
                        _win_ms.append(sum(tail) / len(tail))

                # ── Console print every 4000 packets ──────────────────
                if pkt_count % 4000 == 0:
                    diff = avg_lat_us - latency_us
                    src  = "kernel" if ts_fallbacks == 0 else "userspace"
                    print(f"[LATENCY] seq={seq_no}")
                    print(f"  camera  UTC : {us_to_iso(ts_cam_us)}  {ts_cam_us} us")
                    print(f"  {src:7s} UTC : {us_to_iso(now_us)}  {now_us} us")
                    print(f"latency: {latency_us:,} us    "
                          f"average latency: {avg_lat_us:,} us    "
                          f"diff: {diff:,} us")

            # Always advance past the extension (regardless of profile match)
            # so the forwarded payload slice is correct.
            offset += 4 + ext_body_len

        # ── Forward clean RTP (extension + CSRC stripped) ─────────────────────
        if extension_bit or cc:
            clean = bytearray(12)
            clean[0] = 0x80          # V=2, P=0, X=0, CC=0
            clean[1] = data[1]       # M + PT unchanged
            clean[2:4] = struct.pack(">H", seq_no)
            clean[4:8] = struct.pack(">I", rtp_ts)
            clean[8:12] = data[8:12] # SSRC unchanged
            payload = bytes(clean) + data[offset:]
        else:
            payload = data

        tx.sendto(payload, FORWARD)

threading.Thread(target=receiver, daemon=True).start()

# ── Live plot ─────────────────────────────────────────────────────────────────
fig, ax = plt.subplots(figsize=(14, 6))

line_lat, = ax.plot([], [], color="steelblue",  lw=1,   alpha=0.5,
                    label="Per-sample latency (kernel ts)")
line_win, = ax.plot([], [], color="darkorange",  lw=1.5, alpha=0.9,
                    label=f"Rolling avg (last {WINDOW} samples)")
line_avg, = ax.plot([], [], color="crimson",     lw=2,
                    label="Cumulative avg (all time)")

ax.set_xlabel("Time since start (s)")
ax.set_ylabel("Latency (ms)")
ax.set_title("RTP latency over time")
ax.legend(loc="upper left")
ax.grid(True, alpha=0.3)
fig.tight_layout()

def _update(_frame):
    with _lock:
        if len(_t_s) < 2:
            return
        t   = list(_t_s)
        lat = list(_lat_ms)
        win = list(_win_ms)
        avg = list(_avg_ms)

    line_lat.set_data(t, lat)
    line_win.set_data(t, win)
    line_avg.set_data(t, avg)
    ax.relim()
    ax.autoscale_view()

ani = animation.FuncAnimation(
    fig, _update,
    interval=500,          # refresh every 0.5 s
    blit=False,
    cache_frame_data=False,
)
plt.show()