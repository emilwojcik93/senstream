#!/usr/bin/env python3
"""Makes clips that the player can play. Needs ffmpeg.

    python tools/make-clip.py <folder>                   the two test clips, a flash and a beep every second
    python tools/make-clip.py <folder> <film> [seconds]  a film of your own, or its first seconds

Copy the *.ts files to a folder "Senstream" on a USB stick."""
import os
import subprocess
import sys

W, H = 736, 416                                          # both a multiple of 32: the simplest case for the unit's decoder
SOUND = ["-c:a", "libmp3lame", "-b:a", "128k", "-ar", "48000", "-ac", "2"]
PLAIN = ["-profile:v", "baseline", "-bf", "0"]           # as a phone sends it over Android Auto, which is known to work
FILM = ["-profile:v", "high", "-bf", "3"]                # as Jellyfin makes it: pictures do not come in the order they are shown


def video(kind):
    return ["-c:v", "libx264", "-pix_fmt", "yuv420p", "-level", "3.1", "-b:v", "1500k", "-maxrate", "2000k", "-bufsize", "3000k", "-g", "50"] + kind


def run(args, out):
    subprocess.check_call(["ffmpeg", "-hide_banner", "-loglevel", "error", "-y"] + args + ["-f", "mpegts", out])
    print("%s (%d kB)" % (out, os.path.getsize(out) // 1024))


def test_clip(out, kind, seconds, tone):
    flash = "drawbox=x=0:y=0:w=%d:h=120:color=white:t=fill:enable='lt(mod(t,1),0.079)'" % W
    beep = "aevalsrc='0.4*sin(2*PI*%d*t)*lt(mod(t,1),0.08)':s=48000:d=%d" % (tone, seconds)
    run(["-f", "lavfi", "-i", "testsrc2=s=%dx%d:r=25:d=%d,%s" % (W, H, seconds, flash), "-f", "lavfi", "-i", beep] + video(kind) + SOUND, out)


if __name__ == "__main__":
    if len(sys.argv) < 2: sys.exit(__doc__)
    folder = sys.argv[1]
    os.makedirs(folder, exist_ok=True)
    if len(sys.argv) == 2:
        test_clip(os.path.join(folder, "1-plain.ts"), PLAIN, 60, 1000)
        test_clip(os.path.join(folder, "2-film.ts"), FILM, 60, 700)
    else:
        film = sys.argv[2]
        fit = "scale=%d:%d:force_original_aspect_ratio=decrease,pad=%d:%d:-1:-1" % (W, H, W, H)
        run((["-t", sys.argv[3]] if len(sys.argv) > 3 else []) + ["-i", film, "-map", "0:v:0", "-map", "0:a:0?", "-vf", fit] + video(FILM) + SOUND,
            os.path.join(folder, os.path.splitext(os.path.basename(film))[0] + ".ts"))
