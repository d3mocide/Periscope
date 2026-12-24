#!/usr/bin/env python3
"""Host side of the P1 capture spike.

Sends console commands to the board over the native USB port, receives one
dump-engine snapshot (the whole 64 KiB half of bank 1 that holds it), checks
its CRC, saves it under captures/ (never committed), decodes I/Q (spec section 5)
and plots time domain and spectrum.

  periscope_cap.py --mhz 2437 --div 2 --count 16380 --best 40
"""
import argparse
import json
import time
import zlib
from pathlib import Path

import numpy as np
import serial

RATES = {0: 80e6, 1: 40e6, 2: 20e6, 3: 10e6, 4: 8e6, 5: 4e6, 6: 80e6, 7: 80e6}
SENTINEL = 0x5AA5C33C
ROOT = Path(__file__).resolve().parent.parent
DEFAULT_PORT = "/dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_38:44:BE:28:52:14-if00"


def command(ser, line, want="@OK", timeout=5.0):
    ser.write((line + "\n").encode())
    end = time.time() + timeout
    while time.time() < end:
        raw = ser.readline().decode(errors="replace").strip()
        if raw.startswith(want) or raw.startswith("@ERR"):
            return raw
    raise TimeoutError(f"no reply to {line!r}")


def capture(ser, line, timeout=30.0):
    ser.write((line + "\n").encode())
    end = time.time() + timeout
    hdr, chunks, err = None, [], None
    while time.time() < end:
        raw = ser.readline().decode(errors="replace").strip()
        if raw.startswith("@CAP "):
            hdr = dict(kv.split("=", 1) for kv in raw[5:].split())
            chunks = []
        elif raw.startswith("@HX ") and hdr is not None:
            chunks.append(bytes.fromhex(raw[4:]))
        elif raw.startswith("@END ") and hdr is not None:
            data = b"".join(chunks)
            want = int(raw.split("crc32=")[1], 16)
            got = zlib.crc32(data) & 0xFFFFFFFF
            if got != want or len(data) != 4 * int(hdr["words"]):
                raise IOError(f"bad transfer: {len(data)} bytes, crc {got:08x} vs {want:08x}")
            # an @ERR may follow (capture failed but evidence was sent)
            ser.timeout = 0.3
            tail = ser.readline().decode(errors="replace").strip()
            ser.timeout = 1.0
            if tail.startswith("@ERR"):
                err = tail
            return hdr, np.frombuffer(data, dtype="<u4").copy(), err
        elif raw.startswith("@ERR"):
            raise IOError(raw)
    raise TimeoutError("no capture")


def decode(words):
    i = (words & 0x3FF).astype(np.int32)
    q = ((words >> 10) & 0x3FF).astype(np.int32)
    i[i >= 512] -= 1024
    q[q >= 512] -= 1024
    gain = (words >> 20) & 0xFF
    status = words >> 28
    return i, q, gain, status


def analyse(hdr, words, out_png, title):
    changed = np.nonzero(words != SENTINEL)[0]
    report = {"changed": int(changed.size)}
    if changed.size == 0:
        return report
    lo, hi = int(changed[0]), int(changed[-1])
    report.update(first=lo, last=hi, contiguous=bool(changed.size == hi - lo + 1))
    w = words[lo:hi + 1]
    i, q, gain, status = decode(w)
    x = i.astype(np.float64) + 1j * q
    rate = RATES[int(hdr["div"])]
    mhz = float(hdr["mhz"])
    report.update(
        samples=int(w.size), rate_msps=rate / 1e6,
        i_mean=float(i.mean()), q_mean=float(q.mean()),
        i_rms=float(i.std()), q_rms=float(q.std()),
        clip=int(np.sum((np.abs(i) >= 511) | (np.abs(q) >= 511))),
        gain_values=sorted({int(g) for g in np.unique(gain)})[:16],
        status_values=sorted({int(s) for s in np.unique(status)}),
    )
    # Averaged, windowed spectrum (DC removed so the plot scale is about the signal)
    nfft = 1024
    xs = x - x.mean()
    segs = [xs[k:k + nfft] for k in range(0, xs.size - nfft + 1, nfft // 2)]
    win = np.hanning(nfft)
    psd = np.mean([np.abs(np.fft.fftshift(np.fft.fft(s * win))) ** 2 for s in segs], axis=0)
    psd_db = 10 * np.log10(psd + 1e-12)
    f = mhz + np.fft.fftshift(np.fft.fftfreq(nfft, 1 / rate)) / 1e6
    floor = float(np.median(psd_db))
    report.update(psd_peak_db_over_median=float(psd_db.max() - floor),
                  psd_peak_mhz=float(f[int(np.argmax(psd_db))]))
    # DC spike, measured on the raw samples (no mean removal): the centre bin
    # against the median of the bins 4-40 away on both sides.
    raw = [x[k:k + nfft] for k in range(0, x.size - nfft + 1, nfft // 2)]
    praw = np.mean([np.abs(np.fft.fftshift(np.fft.fft(s * win))) ** 2 for s in raw], axis=0)
    c = nfft // 2
    near = np.r_[praw[c - 40:c - 3], praw[c + 4:c + 41]]
    report.update(dc_spike_db=float(10 * np.log10(praw[c] / np.median(near))),
                  dc_mag=float(abs(x.mean())))

    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    fig, ax = plt.subplots(3, 1, figsize=(10, 9))
    t = np.arange(w.size) / rate * 1e6
    ax[0].plot(t, i, lw=0.4, label="I")
    ax[0].plot(t, q, lw=0.4, label="Q")
    ax[0].set_xlabel("µs"); ax[0].set_ylabel("ADC code"); ax[0].legend(loc="upper right")
    ax[1].plot(t, 20 * np.log10(np.abs(xs) + 1), lw=0.4)
    ax[1].set_xlabel("µs"); ax[1].set_ylabel("|x| dB")
    ax[2].plot(f, psd_db - floor, lw=0.8)
    ax[2].set_xlabel("MHz"); ax[2].set_ylabel("dB over median bin")
    ax[2].grid(alpha=0.3)
    fig.suptitle(title)
    fig.tight_layout()
    fig.savefig(out_png, dpi=110)
    plt.close(fig)
    return report


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default=DEFAULT_PORT)
    ap.add_argument("--mhz", type=int, required=True)
    ap.add_argument("--div", type=int, default=2)
    ap.add_argument("--count", type=int, default=16380)
    ap.add_argument("--best", type=int, default=1, help="keep the strongest of N snapshots")
    ap.add_argument("--tag", default="")
    ap.add_argument("--reanalyse", help="re-run the analysis on a saved .u32 (needs its .json)")
    args = ap.parse_args()

    if args.reanalyse:
        base = Path(args.reanalyse).with_suffix("")
        meta = json.loads(base.with_suffix(".json").read_text())
        words = np.fromfile(base.with_suffix(".u32"), dtype="<u4")
        rep = analyse(meta["header"], words, base.with_suffix(".png"), base.name)
        print(json.dumps(rep, indent=1))
        return
    outdir = ROOT / "captures"
    outdir.mkdir(exist_ok=True)
    with serial.Serial(args.port, 115200, timeout=1.0) as ser:
        time.sleep(0.2)
        ser.reset_input_buffer()
        print(command(ser, f"tune {args.mhz}"))
        line = f"best {args.div} {args.count} {args.best}" if args.best > 1 else f"cap {args.div} {args.count}"
        hdr, words, err = capture(ser, line)
    stamp = time.strftime("%Y%m%d-%H%M%S")
    base = outdir / f"{stamp}_{args.mhz}MHz_div{args.div}{('_' + args.tag) if args.tag else ''}"
    words.tofile(base.with_suffix(".u32"))
    rep = analyse(hdr, words, base.with_suffix(".png"), f"{args.mhz} MHz, {RATES[args.div]/1e6:g} MS/s, {line}")
    out = {"header": hdr, "analysis": rep, "error": err, "files": str(base) + ".{u32,png,json}"}
    base.with_suffix(".json").write_text(json.dumps(out, indent=1))
    print(json.dumps(out, indent=1))


if __name__ == "__main__":
    main()
