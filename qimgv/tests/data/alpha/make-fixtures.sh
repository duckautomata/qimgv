#!/usr/bin/env bash
# Regenerates the transparent videos in this directory. They are committed, so this only needs running when one
# is added or changed; the tests never call it.
#
# All show the same picture, 64x64 of red: the first 24 columns transparent, the next 16 half transparent and the
# rest opaque.
#
# Needs an ffmpeg of version 8 or 9 built with libvpx and libx265 (MSYS2's is), and python3. Hardly any libx265
# can encode an alpha channel, so the HEVC file is put together from two streams by hand.
set -euo pipefail
cd "$(dirname "$0")"

ff() { ffmpeg -hide_banner -loglevel error -y "$@"; }

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

alpha='if(lt(X,24),0,if(lt(X,40),128,255))'

# --- VP8 and VP9 --------------------------------------------------------------------------------------------
red="color=c=red:s=64x64:r=5:d=1,format=yuva420p,geq=lum='lum(X,Y)':cb='cb(X,Y)':cr='cr(X,Y)':a='$alpha'"
# Blue for two pictures and red for eight, which gives the colours a second keyframe and the alpha channel none.
blue_red="color=c=red:s=64x64:r=10:d=1,format=yuva420p,geq=a='$alpha'"
blue_red+=":lum='if(lt(N,2),41,lum(X,Y))':cb='if(lt(N,2),240,cb(X,Y))':cr='if(lt(N,2),110,cr(X,Y))'"
webm=(-b:v 100k -auto-alt-ref 0 -pix_fmt yuva420p -metadata:s:v:0 alpha_mode=1 -flags +bitexact -fflags +bitexact)
ff -bitexact -f lavfi -i "$red" -c:v libvpx-vp9 "${webm[@]}" vp9-alpha.webm
ff -bitexact -f lavfi -i "$blue_red" -c:v libvpx "${webm[@]}" vp8-alpha.webm

# --- HEVC, the way Apple encodes it ---------------------------------------------------------------------------
# One stream with the colours, multiplied by the alpha channel, and one with the alpha channel. Every picture is a
# keyframe, and as the streams have the same settings, a different layer number is all the second one needs.
x265=(-c:v libx265 -crf 8 -x265-params keyint=1:info=0:log-level=error -f hevc)
ff -bitexact -f lavfi -i "color=c=black:s=64x64:r=2:d=1,format=gbrp,geq=r='$alpha':g=0:b=0,format=yuv420p" \
    "${x265[@]}" "$work/colour.hevc"
ff -bitexact -f lavfi -i "color=c=black:s=64x64:r=2:d=1,format=yuv420p,geq=lum='$alpha':cb=128:cr=128" \
    "${x265[@]}" "$work/alpha.hevc"
python3 - "$work" <<'PY'
import sys
work = sys.argv[1]
def units(name):
    return open(f'{work}/{name}', 'rb').read().replace(b'\0\0\0\1', b'\0\0\1').split(b'\0\0\1')[1:]
kind = lambda unit: unit[0] >> 1 & 63
second = lambda unit: unit[:1] + bytes([unit[1] | 8]) + unit[2:] # layer 1 instead of 0
colour, alpha = units('colour.hevc'), units('alpha.hevc')
sets = [unit for unit in colour if kind(unit) in (33, 34)][:2]
assert sets == [unit for unit in alpha if kind(unit) in (33, 34)][:2]
# A video parameter set of Apple's: two layers, the second one the alpha channel of the first.
out = [bytes.fromhex('40010c11ffff016000000300b0000003000003005d1940bf5d0800083020a400000300000300c520')]
out += sets + [second(unit) for unit in sets]
for pair in zip([unit for unit in colour if kind(unit) < 32], [unit for unit in alpha if kind(unit) < 32]):
    out += [pair[0], second(pair[1])]
open(f'{work}/joined.hevc', 'wb').write(b''.join(b'\0\0\0\1' + unit for unit in out))
PY
ff -f hevc -framerate 2 -i "$work/joined.hevc" -c copy -bsf:v setts=ts=N/2/TB -bitexact -tag:v hvc1 hevc-alpha.mov
# The message that the colours have been multiplied. Apple has it among the parameter sets, ffmpeg not.
python3 - hevc-alpha.mov <<'PY'
import struct, sys
data = bytearray(open(sys.argv[1], 'rb').read())
message = bytes.fromhex('4e01a50410007f9080')
message = b'\x27' + struct.pack('>HH', 1, len(message)) + message
at = 0
for box in (b'moov', b'trak', b'mdia', b'minf', b'stbl', b'stsd', b'hvc1', b'hvcC'):
    while data[at + 4:at + 8] != box:
        at += struct.unpack_from('>I', data, at)[0]
    size = struct.unpack_from('>I', data, at)[0]
    struct.pack_into('>I', data, at, size + len(message))
    end = at + size
    at += 8 + {b'stsd': 8, b'hvc1': 78}.get(box, 0)
data[at + 22] += 1 # number of arrays
data[end:end] = message
open(sys.argv[1], 'wb').write(data)
PY
# ffmpeg loses the parameter sets of the alpha channel when it copies such a file (7.1 to 9.1 do).
ff -i hevc-alpha.mov -c copy -bitexact -tag:v hvc1 hevc-alpha-copied.mp4
