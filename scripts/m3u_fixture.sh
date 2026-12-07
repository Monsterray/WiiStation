#!/bin/bash
# m3u_fixture.sh -- the two playlists of scripts/chains/dc_ff9m3u.txt, in .runs/m3u_fixture (Docs/reference/DISC_CHANGE.md).
#   FF9M3U   CRLF line ends; four discs written four ways: a full path, ..\ with backslashes, a leading slash and ../
#   FF9M3U8  eight entries (disc 1 eight times): the prompt's list wraps and scrolls
# Run it, then:
#   WSX_EXTRA_ISOS=.runs/m3u_fixture WSX_ISOS="Tests/FF9M3U,Tests/FF9M3U8,Final Fantasy IX/Final Fantasy IX [U] [Disc 1] [SLUS-01251],<discs 2-4>" \
#     scripts/wsx.sh chain NAME dc_ff9m3u.txt --fast --card .runs/ff9card/saves
set -e
cd "$(dirname "$0")/.."
out=.runs/m3u_fixture/Tests
d1='sd:/wiistation/isos/Final Fantasy IX/Final Fantasy IX [U] [Disc 1] [SLUS-01251]/Final Fantasy IX [U] [Disc 1] [SLUS-01251].cue'
mkdir -p "$out/FF9M3U" "$out/FF9M3U8"
{
	printf '#EXTM3U\r\n#EXTINF:-1,Disc 1\n%s\n' "$d1"
	printf '..\\Final Fantasy IX\\Final Fantasy IX [U] [Disc 2] [SLUS-01295]\\Final Fantasy IX [U] [Disc 2] [SLUS-01295].cue\r\n'
	printf '/wiistation/isos/Final Fantasy IX/Final Fantasy IX [U] [Disc 3] [SLUS-01296]/Final Fantasy IX [U] [Disc 3] [SLUS-01296].cue\r\n'
	printf '../Final Fantasy IX/Final Fantasy IX [U] [Disc 4] [SLUS-01297]/Final Fantasy IX [U] [Disc 4] [SLUS-01297].cue\r\n'
} > "$out/FF9M3U/FF9.m3u"
{
	printf '#EXTM3U\n'
	for i in 1 2 3 4 5 6 7 8; do printf '%s\n' "$d1"; done
} > "$out/FF9M3U8/FF9.m3u"
echo "playlists in $out"
