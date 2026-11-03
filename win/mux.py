#!/usr/bin/env python3
"""Mux an ares-cap capture (<base>_video.mp4 + <base>.pcm + <base>.json) into <base>.mp4.
usage: mux.py <base> [--scale N] [--out file.mp4] [--crf 12]
The video stream is retimed to the core's exact frame rate (from the json)."""
import json, subprocess, sys

def main():
    a = sys.argv[1:]
    base = a[0]; scale = 1; out = base + '.mp4'; crf = '12'
    i = 1
    while i < len(a):
        if a[i] == '--scale': scale = int(a[i+1]); i += 2
        elif a[i] == '--out': out = a[i+1]; i += 2
        elif a[i] == '--crf': crf = a[i+1]; i += 2
        else: i += 1
    m = json.load(open(base + '.json'))
    w, h, fps = m['width'], m['height'], m['fps']
    vf = f'scale={w*scale}:{h*scale}:flags=neighbor,format=yuv420p' if scale > 1 else 'format=yuv420p'
    cmd = ['ffmpeg', '-v', 'error', '-y',
           '-r', f'{fps:.6f}', '-i', base + '_video.mp4',
           '-f', 's16le', '-ar', '48000', '-ac', '2', '-i', base + '.pcm',
           '-vf', vf, '-c:v', 'libx264', '-preset', 'slow', '-crf', crf, '-pix_fmt', 'yuv420p',
           '-c:a', 'aac', '-b:a', '256k', '-shortest', '-movflags', '+faststart', out]
    subprocess.run(cmd, check=True)
    print('wrote', out)

if __name__ == '__main__':
    main()
