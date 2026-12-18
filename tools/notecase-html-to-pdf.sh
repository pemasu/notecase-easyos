#!/bin/sh
# notecase-html-to-pdf.sh - NoteCase post-export script: HTML -> PDF
# Copyright (C) 2026 pemasu
# SPDX-License-Identifier: GPL-3.0-only
#
# NoteCase calls this with the exported file as $1.
# Uses the Chromium/Chrome already in EasyOS in headless print-to-pdf
# mode, no new dependency.
# The PDF is written next to the HTML file, same name, .pdf extension.
#
# Installed with the package to /usr/bin/. NoteCase
# itself creates the [Export] PostExport "Convert to PDF" INI entry
# pointing here at startup (and EmbedCSS=1 if unset), so deleting
# ~/.notecase/notecase.ini does not lose PDF export. In the export
# dialog tick "Post-export script:" with "Convert to PDF" selected.
#
# EasyOS note: /usr/bin/chromium is a wrapper that runs the browser
# as its own user "chromium". That user cannot read /root/*.html,
# cannot write the PDF into /root and cannot use a root-owned
# profile dir in /tmp - and the wrapper still exits 0, so no PDF
# appears. This script therefore
#   1. prefers the real binary (/usr/lib/chromium/chromium or
#      /usr/bin/chromium.bin), run as root with --no-sandbox, and
#   2. falls back to a staging copy in a world-accessible temp dir
#      that also the "chromium" user can read and write.
# Every attempt is logged to /tmp/notecase-pdf.log, including the
# browser's stderr. An empty or missing PDF counts as failure and
# the next attempt is tried; exit 0 alone is never trusted.
#
# An existing PDF is never deleted up front. Every attempt writes
# into the private staging dir; only a verified PDF is copied next
# to the destination under a temporary name and then renamed over
# the old PDF in one step. If every attempt fails (or the disk is
# full), the previous PDF stays exactly as it was.
#
# Runs in the background: the first invocation detaches itself
# (setsid/nohup) and returns at once so NoteCase stays responsive
# while Chromium works; the yad result dialog appears only when
# the PDF is ready. A lock per destination PDF prevents duplicate
# conversions if the same export is run again meanwhile.
#
# The browser environment is isolated in the staging dir: HOME,
# XDG_RUNTIME_DIR, XDG_CACHE_HOME, XDG_CONFIG_HOME and TMPDIR all
# point there (world-accessible), and the session D-Bus address is
# dropped. Inheriting root's XDG_RUNTIME_DIR/XDG_* (e.g.
# /run/user/0, /root/.cache) breaks the wrapper's "chromium" user,
# which cannot enter those dirs - the failure then depends on how
# NoteCase was launched, not on where this script is installed.

HTML="$1"
LOG="/tmp/notecase-pdf.log"

notify() {
    # $1 = text (\n = line break), $2 = icon (dialog-information / dialog-error)
    TEXT="$(printf '%b' "$1")"
    if command -v yad >/dev/null 2>&1; then
        yad --title="NoteCase PDF" --image="$2" --text="$TEXT" \
            --button="OK:0" --width=520 --center 2>/dev/null
    else
        echo "$TEXT" >&2
    fi
}

log() {
    printf '%s %s\n' "$(date '+%Y-%m-%d %H:%M:%S')" "$*" >>"$LOG" 2>/dev/null
}

# Absolute path for the file:// URL and the PDF destination.
case "$HTML" in
    /*) ABS="$HTML" ;;
    "") ABS="" ;;
    *)  ABS="$(pwd)/$HTML" ;;
esac
PDF="${ABS%.*}.pdf"
PDFDIR="$(dirname "$PDF")"

# --- Detach to background -------------------------------------------
# NoteCase must not freeze while Chromium converts. The first
# invocation takes a lock for this destination PDF, snapshots the
# HTML (fast copy, so a re-export cannot change the input under
# the worker), spawns a detached copy of itself and returns
# immediately. The worker (NOTECASE_PDF_BG=1) does the conversion
# and shows the result dialog when done.
lock_hash() {
    if command -v md5sum >/dev/null 2>&1; then
        printf '%s' "$1" | md5sum | cut -d' ' -f1
    else
        printf '%s' "$1" | cksum | tr ' ' '-'
    fi
}
LOCK="/tmp/notecase-pdf-$(lock_hash "$PDF").lock"

lock_is_live() {
    # Live if the worker pid exists, or the lock is fresh and the
    # worker has not written its pid yet.
    if [ -f "$LOCK/pid" ]; then
        LPID="$(cat "$LOCK/pid" 2>/dev/null)"
        case "$LPID" in ''|*[!0-9]*) return 1 ;; esac
        kill -0 "$LPID" 2>/dev/null || return 1
        # Guard against pid reuse when /proc is available.
        if [ -r "/proc/$LPID/cmdline" ]; then
            tr '\0' ' ' <"/proc/$LPID/cmdline" 2>/dev/null |
                grep -q "notecase-html-to-pdf" || return 1
        fi
        return 0
    fi
    NOW="$(date +%s)"
    MTIME="$(stat -c %Y "$LOCK" 2>/dev/null || echo 0)"
    [ $((NOW - MTIME)) -lt 15 ]
}

if [ "$NOTECASE_PDF_BG" != "1" ]; then
    if ! mkdir "$LOCK" 2>/dev/null; then
        if lock_is_live; then
            log "duplicate export skipped, conversion already running: $PDF"
            exit 0
        fi
        rm -rf "$LOCK"
        mkdir "$LOCK" 2>/dev/null || {
            log "duplicate export skipped, lock busy: $PDF"
            exit 0
        }
    fi
    printf '%s\n' "$PDF" >"$LOCK/target" 2>/dev/null
    # Snapshot the HTML now; the worker uses it for the staging
    # copy. Direct mode still reads the original path first.
    SNAPDIR=""
    if [ -f "$ABS" ]; then
        SNAPDIR="$(mktemp -d /tmp/notecase-pdf-snap.XXXXXX 2>/dev/null)"
        if [ -n "$SNAPDIR" ]; then
            chmod 777 "$SNAPDIR"
            if cp "$ABS" "$SNAPDIR/input.html" 2>/dev/null; then
                chmod 644 "$SNAPDIR/input.html"
            else
                rm -rf "$SNAPDIR"; SNAPDIR=""
            fi
        fi
    fi
    SELF="$0"
    case "$SELF" in
        */*) ;;
        *) SELF="$(command -v "$SELF" 2>/dev/null || echo "$SELF")" ;;
    esac
    # Detach: own session if possible, ignore hangup otherwise.
    # stdin/stdout/stderr are closed off so NoteCase never waits
    # on a pipe held by the worker. DISPLAY etc. are inherited,
    # so the worker's yad dialog still appears on this desktop.
    # Run via sh if the execute bit is missing, so a plain copy
    # without chmod +x still converts instead of dying silently.
    if [ -x "$SELF" ]; then RUNNER=""; else RUNNER="sh"; fi
    if command -v setsid >/dev/null 2>&1; then
        NOTECASE_PDF_BG=1 NOTECASE_PDF_SNAPDIR="$SNAPDIR" \
            setsid $RUNNER "$SELF" "$HTML" </dev/null >/dev/null 2>&1 &
    elif command -v nohup >/dev/null 2>&1; then
        NOTECASE_PDF_BG=1 NOTECASE_PDF_SNAPDIR="$SNAPDIR" \
            nohup $RUNNER "$SELF" "$HTML" </dev/null >/dev/null 2>&1 &
    else
        NOTECASE_PDF_BG=1 NOTECASE_PDF_SNAPDIR="$SNAPDIR" \
            $RUNNER "$SELF" "$HTML" </dev/null >/dev/null 2>&1 &
    fi
    log "background conversion started: $ABS -> $PDF"
    exit 0
fi

# Worker: record pid for the duplicate check, clean up lock and
# snapshot on every exit path.
printf '%s\n' "$$" >"$LOCK/pid" 2>/dev/null
WORK=""
TMPPDF=""
cleanup() {
    [ -n "$TMPPDF" ] && rm -f "$TMPPDF"
    [ -n "$WORK" ] && rm -rf "$WORK"
    [ -n "$NOTECASE_PDF_SNAPDIR" ] && rm -rf "$NOTECASE_PDF_SNAPDIR"
    if [ "$(cat "$LOCK/pid" 2>/dev/null)" = "$$" ]; then
        rm -rf "$LOCK"
    fi
}
trap cleanup EXIT
trap 'cleanup; exit 130' INT
trap 'cleanup; exit 143' TERM

if [ -z "$HTML" ] || [ ! -f "$HTML" ]; then
    notify "PDF export failed: exported HTML file not found: $HTML" dialog-error
    exit 1
fi
if [ ! -w "$PDFDIR" ]; then
    notify "PDF export failed: cannot write to folder:\n$PDFDIR\nHTML file kept:\n$ABS" dialog-error
    exit 1
fi

# Browser candidates, real binary first (see EasyOS note above).
# NOTECASE_PDF_BROWSER can force a specific browser for testing.
CANDIDATES=""
[ -n "$NOTECASE_PDF_BROWSER" ] && CANDIDATES="$NOTECASE_PDF_BROWSER"
for b in /usr/lib/chromium/chromium /usr/bin/chromium.bin \
         /usr/lib/chromium-browser/chromium \
         chromium chromium-browser google-chrome google-chrome-stable chrome; do
    case " $CANDIDATES " in *" $b "*) continue ;; esac
    if [ -x "$b" ] || command -v "$b" >/dev/null 2>&1; then
        CANDIDATES="$CANDIDATES $b"
    fi
done
if [ -z "$CANDIDATES" ]; then
    notify "PDF export failed: no Chromium/Chrome found." dialog-error
    exit 1
fi

WORK="$(mktemp -d /tmp/notecase-pdf.XXXXXX)" || exit 1
chmod 777 "$WORK"
# Isolated, world-accessible browser environment (see header).
# XDG_RUNTIME_DIR must be private-ish but enterable by the
# "chromium" user too, hence 777 inside the 777 staging dir.
mkdir -p "$WORK/runtime" "$WORK/cache" "$WORK/config"
chmod 777 "$WORK/runtime" "$WORK/cache" "$WORK/config"

# Staging copy: readable by the "chromium" user too, plain ASCII
# name so the file:// URL needs no escaping. NoteCase embeds
# images as base64; set EmbedCSS=1 in notecase.ini so the CSS is
# embedded as well and nothing external is needed.
if [ -n "$NOTECASE_PDF_SNAPDIR" ] && [ -f "$NOTECASE_PDF_SNAPDIR/input.html" ]; then
    cp "$NOTECASE_PDF_SNAPDIR/input.html" "$WORK/input.html" && chmod 644 "$WORK/input.html"
else
    cp "$ABS" "$WORK/input.html" && chmod 644 "$WORK/input.html"
fi

# Root needs --no-sandbox. Harmless for the wrapper user too.
SANDBOX=""
[ "$(id -u)" = "0" ] && SANDBOX="--no-sandbox"

# Percent-encode the characters that would break a file:// URL.
urlencode_path() {
    printf '%s' "$1" | sed 's/%/%25/g; s/ /%20/g; s/#/%23/g; s/?/%3F/g'
}

pdf_ok() {
    # Non-empty and really a PDF, not an error page or empty file.
    [ -s "$1" ] && [ "$(head -c 4 "$1" 2>/dev/null)" = "%PDF" ]
}

# install_pdf FILE: put a finished, verified PDF in place without
# ever leaving the destination missing or half written. The copy
# goes to a temporary name in the destination folder (same
# filesystem), is verified again, and only then renamed over the
# old PDF. On any failure the old PDF is left untouched.
install_pdf() {
    TMPPDF="$PDFDIR/.notecase-pdf.$$.tmp"
    SRCSIZE="$(wc -c <"$1" | tr -d ' ')"
    if cp "$1" "$TMPPDF" 2>>"$LOG" && pdf_ok "$TMPPDF" &&
       [ "$(wc -c <"$TMPPDF" | tr -d ' ')" = "$SRCSIZE" ] &&
       mv -f "$TMPPDF" "$PDF" 2>>"$LOG"; then
        TMPPDF=""
        return 0
    fi
    log "could not put the new PDF in place, previous PDF (if any) kept: $PDF"
    rm -f "$TMPPDF"
    TMPPDF=""
    return 1
}

ATTEMPT=0
# try_pdf BROWSER HEADLESS_FLAG HEADER_FLAG MODE
# MODE=direct: original HTML path (keeps relative CSS/image links
#              working).
# MODE=stage:  staging copy in $WORK (works when the browser runs
#              as the "chromium" user without access to /root).
# In both modes the browser writes the PDF into $WORK; the
# destination is replaced only by install_pdf after verification.
try_pdf() {
    ATTEMPT=$((ATTEMPT + 1))
    PROFILE="$WORK/profile.$ATTEMPT"
    mkdir -p "$PROFILE" && chmod 777 "$PROFILE"
    OUT="$WORK/output.$ATTEMPT.pdf"
    if [ "$4" = "stage" ]; then
        URL="file://$WORK/input.html"
    else
        URL="file://$(urlencode_path "$ABS")"
    fi
    rm -f "$OUT"
    log "attempt $ATTEMPT: $1 $2 $3 mode=$4 url=$URL out=$OUT"
    # timeout guards against a hung browser; not all systems have it.
    if command -v timeout >/dev/null 2>&1; then
        TIMEOUT="timeout 30"
    else
        TIMEOUT=""
    fi
    env -u DBUS_SESSION_BUS_ADDRESS \
        HOME="$WORK" TMPDIR="$WORK" \
        XDG_RUNTIME_DIR="$WORK/runtime" \
        XDG_CACHE_HOME="$WORK/cache" \
        XDG_CONFIG_HOME="$WORK/config" \
        $TIMEOUT "$1" "$2" --disable-gpu --disable-dev-shm-usage \
        $SANDBOX --no-first-run --no-default-browser-check \
        --disable-crash-reporter --no-zygote \
        --user-data-dir="$PROFILE" \
        $3 \
        --print-to-pdf="$OUT" \
        "$URL" >>"$LOG" 2>&1
    STATUS=$?
    SIZE=0
    [ -f "$OUT" ] && SIZE="$(wc -c <"$OUT" | tr -d ' ')"
    log "attempt $ATTEMPT: exit=$STATUS pdf_bytes=$SIZE"
    if pdf_ok "$OUT"; then
        install_pdf "$OUT" && return 0
    fi
    rm -f "$OUT"
    return 1
}

log "=== PDF export: $ABS -> $PDF (candidates:$CANDIDATES)"
log "script=$0 uid=$(id -u) work=$WORK"
ls -l "$0" >>"$LOG" 2>&1
log "inherited XDG_RUNTIME_DIR=${XDG_RUNTIME_DIR:-} XDG_CACHE_HOME=${XDG_CACHE_HOME:-} XDG_CONFIG_HOME=${XDG_CONFIG_HOME:-} DISPLAY=${DISPLAY:-}"

# Round 1: current headless mode, no header/footer.
# Round 2: plain --headless and the old header flag spelling, in
# case this Chromium build wants those instead.
for ROUND in 1 2; do
    if [ "$ROUND" = "1" ]; then
        HEADLESS="--headless=new"; HEADER="--no-pdf-header-footer"
    else
        HEADLESS="--headless"; HEADER="--print-to-pdf-no-header"
    fi
    for BROWSER in $CANDIDATES; do
        # Real binary first tries direct, wrapper first staging;
        # then each tries the other mode.
        case "$BROWSER" in
            */*) MODES="direct stage" ;;
            *)   MODES="stage direct" ;;
        esac
        for MODE in $MODES; do
            if try_pdf "$BROWSER" "$HEADLESS" "$HEADER" "$MODE"; then
                SIZE="$(wc -c <"$PDF" | tr -d ' ')"
                log "success: $PDF ($SIZE bytes)"
                notify "PDF created ($SIZE bytes):\n$PDF" dialog-information
                exit 0
            fi
        done
    done
done

log "all attempts failed"
TAIL="$(tail -n 8 "$LOG" 2>/dev/null)"
if [ -f "$PDF" ]; then
    KEPT="\nPrevious PDF left unchanged:\n$PDF"
else
    KEPT=""
fi
notify "PDF export failed after $ATTEMPT attempts.\nHTML file kept:\n$ABS$KEPT\nLog: $LOG\n$TAIL" dialog-error
exit 1
