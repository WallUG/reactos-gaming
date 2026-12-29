#!/usr/bin/env python3
"""Run a script on the installed regression image with an emulated sound card.

Same as ``apprun.py run`` (base disk, ``--script`` in place of nt6regtest.cmd,
serial log), plus a QEMU sound card whose output goes to a WAV file on the
host (``-audiodev wav``). The WAV file shows whether the guest really played
samples: ``--check-wav`` fails when it has no non-zero sample.

Cards: ac97 (``-device AC97``), hda (``intel-hda`` + ``hda-output``), sb16,
es1370, none.
"""

import argparse
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import apprun  # noqa: E402

CARDS = {
    "ac97": ["-device", "AC97,audiodev=snd0"],
    "hda": ["-device", "intel-hda", "-device", "hda-output,audiodev=snd0"],
    "sb16": ["-device", "sb16,audiodev=snd0"],
    "es1370": ["-device", "ES1370,audiodev=snd0"],
    "none": [],
}


def wav_stats(path):
    data = Path(path).read_bytes() if Path(path).exists() else b""
    if len(data) < 44 or data[:4] != b"RIFF":
        return 0, 0
    samples = data[44:]
    count = len(samples) // 2
    nonzero = sum(1 for (value,) in struct.iter_unpack("<h", samples[:count * 2]) if value)
    return count, nonzero


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--base", type=Path, required=True)
    parser.add_argument("--work-dir", type=Path, required=True)
    parser.add_argument("--script", type=Path, required=True)
    parser.add_argument("--card", choices=sorted(CARDS), default="ac97")
    parser.add_argument("--app-dir", type=Path)
    parser.add_argument("--copy", action="append")
    parser.add_argument("--windir", default="Windows")
    parser.add_argument("--mtools-dir")
    parser.add_argument("--timeout", type=int, default=600)
    parser.add_argument("--shot-every", type=int, default=60)
    parser.add_argument("--memory", type=int, default=2048)
    parser.add_argument("--smp", type=int, default=2)
    parser.add_argument("--cpu", default="qemu32")
    parser.add_argument("--keep-disk", action="store_true")
    parser.add_argument("--done-marker", default=apprun.DONE_MARKER)
    parser.add_argument("--check-wav", action="store_true")
    args = parser.parse_args()

    args.work_dir.mkdir(parents=True, exist_ok=True)
    wav = (args.work_dir / "audio.wav").resolve()
    if wav.exists():
        wav.unlink()
    extra = []
    if args.card != "none":
        extra = ["-audiodev", f"wav,id=snd0,path={wav}"] + CARDS[args.card]
    plain = apprun.qemu_command

    def with_audio(*a, **k):
        return plain(*a, **k) + extra

    apprun.qemu_command = with_audio
    rc = apprun.run_app(args)
    count, nonzero = wav_stats(wav)
    print(f"wav: {wav} samples={count} nonzero={nonzero}")
    if args.check_wav and nonzero == 0:
        return rc or 3
    return rc


if __name__ == "__main__":
    raise SystemExit(main())
