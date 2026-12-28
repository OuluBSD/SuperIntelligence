#!/usr/bin/env bash
# Squawk subtitle harvest (F2 lineage) -- Linux twin of the Windows-era
# harvest.ps1 ops tooling, deliberately kept OUTSIDE the C++ packages
# ("Harvest stays outside by design"; the pipeline consumes whatever lands
# in the corpus: <channel-dir>/<upload_date>-<video_id>.vtt).
#
# Downloads SUBTITLES ONLY (no video blobs) for the N most recent videos
# per channel. Channel handles come from a chans file (one per line, '#'
# comments and blank lines ignored); the checked-in scripts/squawk-chans.txt
# is the single source of truth on this line.
#
# Contract carried over from harvest.ps1: @handle/videos URL shape, en.*+en
# subtitle languages, vtt/best format, info-json alongside each track,
# 1.5 s request/subtitle sleeps, 4 s spacing between channels, per-run
# harvest log beside the corpus root.
# Re-run behaviour (faithful to harvest.ps1): every run re-fetches each
# channel's top-N window and rewrites the subtitle files with identical
# content -- yt-dlp has no skip for subtitle writes under --skip-download,
# and --download-archive records nothing in that mode either (both verified
# live 2026-12-28 during task 15). Cost stays bounded by the sleep spacing.
#
# Usage: squawk_harvest.sh [-L N] [-c CHANS_FILE] [-C CORPUS_DIR] [--simulate]
#   -L N          most-recent window per channel (default 5)
#   -c FILE       channel-list file (default: scripts/squawk-chans.txt)
#   -C DIR        corpus dir      (default: $SQUAWK_CORPUS or ~/squawk/corpus)
#   --simulate    dry run (--simulate through to yt-dlp; nothing written)
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
LIMIT=5
CHAN_FILE="$SCRIPT_DIR/squawk-chans.txt"
CORPUS="${SQUAWK_CORPUS:-$HOME/squawk/corpus}"
YTDLP="${SQUAWK_YTDLP:-$HOME/venv/bin/yt-dlp}"
SIMULATE=0

while [ $# -gt 0 ]; do
	case "$1" in
		-L) LIMIT="$2"; shift 2 ;;
		-c) CHAN_FILE="$2"; shift 2 ;;
		-C) CORPUS="$2"; shift 2 ;;
		--simulate) SIMULATE=1; shift ;;
		*) echo "usage: $0 [-L N] [-c CHANS_FILE] [-C CORPUS_DIR] [--simulate]" >&2; exit 2 ;;
	esac
done

[ -x "$YTDLP" ] || { echo "yt-dlp not executable at $YTDLP (fleet recipe: python3 -m venv ~/venv && ~/venv/bin/pip install yt-dlp)" >&2; exit 1; }
[ -f "$CHAN_FILE" ] || { echo "channel list not found: $CHAN_FILE" >&2; exit 1; }

mkdir -p "$CORPUS"
STAMP="$(date +%Y%m%d-%H%M%S)"
LOG="$(dirname "$CORPUS")/harvest-$STAMP.log"

# Strip CR/spaces, drop blanks and comments; keep file order.
mapfile -t CHANNELS < <(sed 's/\r$//; s/^[[:space:]]*//; s/[[:space:]]*$//' "$CHAN_FILE" | grep -v '^$\|^#' || true)
[ "${#CHANNELS[@]}" -gt 0 ] || { echo "no channels in $CHAN_FILE" >&2; exit 1; }

{
	echo "channels: ${#CHANNELS[@]} -> ${CHANNELS[*]}"
	echo "limit: $LIMIT  corpus: $CORPUS  simulate: $SIMULATE"
} | tee -a "$LOG" >/dev/null

FAILURES=0
for h in "${CHANNELS[@]}"; do
	out_dir="$CORPUS/$h"
	mkdir -p "$out_dir"
	url="https://www.youtube.com/@$h/videos"
	args=(--skip-download --write-subs --write-auto-subs
	      --sub-langs 'en.*,en' --sub-format 'vtt/best'
	      --ignore-errors
	      --playlist-items "1:$LIMIT"
	      --sleep-requests 1.5 --sleep-subtitles 1.5
	      --write-info-json
	      -o "$out_dir/%(upload_date)s-%(id)s.%(ext)s")
	if [ "$SIMULATE" -eq 1 ]; then
		args+=(--simulate)
	fi
	echo "=== [$h] start $(date -Is)" | tee -a "$LOG" >/dev/null
	if "$YTDLP" "${args[@]}" "$url" >>"$LOG" 2>&1; then
		echo "=== [$h] exit=0 $(date -Is)" | tee -a "$LOG" >/dev/null
	else
		echo "=== [$h] exit=$? FAILED $(date -Is)" | tee -a "$LOG" >/dev/null
		FAILURES=$((FAILURES + 1))
	fi
	sleep 4   # polite spacing between channels
done

echo "DONE $STAMP -> $LOG (failures: $FAILURES)" | tee -a "$LOG"
[ "$FAILURES" -eq 0 ]