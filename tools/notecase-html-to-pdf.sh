#!/bin/sh
# notecase-html-to-pdf.sh - NoteCase post-export script: HTML -> PDF
# Copyright (C) 2026 pemasu
# SPDX-License-Identifier: GPL-3.0-only
#
# NoteCase calls this with the exported file as $1.
# Uses the Chromium/Chrome already in EasyOS in headless print-to-pdf
# mode, no new dependency. If no browser is found or every browser
# attempt fails, a Ghostscript fallback (gs, preinstalled in EasyOS
# with CUPS) converts the HTML to plain text and then via
# PostScript to PDF, set in DejaVu Sans (installed in EasyOS;
# Courier/NimbusMonoPS are not in its Ghostscript and give
# invalidfont). The fallback is text only: formatting and
# images are omitted, but the document text, headings and lists
# are kept. Set NOTECASE_PDF_FORCE_GS=1 to test the fallback
# without removing Chromium, e.g.
#   NOTECASE_PDF_FORCE_GS=1 /usr/bin/notecase-html-to-pdf.sh file.html
# or launch NoteCase with that variable set and export as usual.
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


# --- Ghostscript fallback -------------------------------------------
# HTML -> plain text -> PostScript -> gs -sDEVICE=pdfwrite.
# Text extraction is a single awk pass (no html2text/sed dialect
# dependency): records are split on "<", head/style/script/title
# content and tag attributes (base64 images) are dropped, block
# tags become line breaks, common and numeric entities decoded.
# The built-in PostScript generator is tried first because it is
# fully under our control; enscript/a2ps are further attempts.
# Every stage is logged with byte sizes, empty extracted text
# stops the fallback before gs runs, and a produced PDF is only
# accepted if gs txtwrite can read real text back out of it - a
# blank page therefore never replaces the previous PDF.
# NOTECASE_PDF_GS can force a specific gs for testing, and
# NOTECASE_PDF_PS_MAKER=builtin|enscript|a2ps a single maker.

file_size() {
    if [ -f "$1" ]; then wc -c <"$1" | tr -d ' '; else echo 0; fi
}

html_to_text() {
    # $1 = HTML file, $2 = text output (UTF-8)
    LC_ALL=C awk '
        function decode(s,   out, pre, ent, code, i, ch, hex, d) {
            out = ""
            while (match(s, /&(#x[0-9A-Fa-f]+|#[0-9]+|nbsp|lt|gt|quot|apos|amp|auml|ouml|Auml|Ouml|aring|Aring|uuml|Uuml|eacute|Eacute|agrave|egrave|szlig|copy|reg|deg|hellip|mdash|ndash);/)) {
                pre = substr(s, 1, RSTART - 1)
                ent = substr(s, RSTART + 1, RLENGTH - 2)
                s = substr(s, RSTART + RLENGTH)
                if (ent == "nbsp") ch = " "
                else if (ent == "lt") ch = "<"
                else if (ent == "gt") ch = ">"
                else if (ent == "quot") ch = "\""
                else if (ent == "apos") ch = "\047"
                else if (ent == "amp") ch = "&"
                else if (ent == "hellip") ch = "..."
                else if (ent == "mdash" || ent == "ndash") ch = "-"
                else if (ent ~ /^(auml|ouml|Auml|Ouml|aring|Aring|uuml|Uuml|eacute|Eacute|agrave|egrave|szlig|copy|reg|deg)$/) {
                    # Latin-1 named entities -> UTF-8 bytes
                    code = (ent == "auml") ? 228 : (ent == "ouml") ? 246 : \
                           (ent == "Auml") ? 196 : (ent == "Ouml") ? 214 : \
                           (ent == "aring") ? 229 : (ent == "Aring") ? 197 : \
                           (ent == "uuml") ? 252 : (ent == "Uuml") ? 220 : \
                           (ent == "eacute") ? 233 : (ent == "Eacute") ? 201 : \
                           (ent == "agrave") ? 224 : (ent == "egrave") ? 232 : \
                           (ent == "szlig") ? 223 : (ent == "copy") ? 169 : \
                           (ent == "reg") ? 174 : 176
                    ch = sprintf("%c%c", 192 + int(code / 64), \
                                 128 + (code % 64))
                }
                else {
                    if (substr(ent, 1, 2) == "#x") {
                        hex = substr(ent, 3); code = 0
                        for (i = 1; i <= length(hex); i++) {
                            d = index("0123456789abcdef", \
                                      tolower(substr(hex, i, 1))) - 1
                            code = code * 16 + d
                        }
                    } else code = substr(ent, 2) + 0
                    if (code >= 32 && code < 127) ch = sprintf("%c", code)
                    else if (code >= 160 && code <= 255)
                        ch = sprintf("%c%c", 192 + int(code / 64), \
                                     128 + (code % 64))
                    else ch = " "
                }
                out = out pre ch
            }
            return out s
        }
        BEGIN { RS = "<"; skip = "" }
        NR == 1 {
            if ($0 ~ /[^ \t\r\n]/) printf "%s", decode($0)
            next
        }
        {
            gt = index($0, ">")
            if (gt == 0) {
                if (skip == "") printf "%s", decode($0)
                next
            }
            tag = substr($0, 1, gt - 1)
            rest = substr($0, gt + 1)
            t = tolower(tag)
            sub(/^[ \t]+/, "", t)
            closing = 0
            if (substr(t, 1, 1) == "/") { closing = 1; t = substr(t, 2) }
            name = t
            sub(/[ \t\/].*$/, "", name)
            if (skip != "") {
                if (closing && name == skip) {
                    skip = ""
                    printf "%s", decode(rest)
                }
                next
            }
            if (!closing && (name == "head" || name == "style" || \
                             name == "script" || name == "title")) {
                skip = name
                next
            }
            if (name == "br" || name == "hr") {
                printf "\n%s", decode(rest); next
            }
            if (name == "li" && !closing) {
                printf "\n- %s", decode(rest); next
            }
            if (name == "p" || name == "dt" || name ~ /^h[1-6]$/) {
                printf "\n\n%s", decode(rest); next
            }
            if (name == "div" || name == "dd" || name == "dl" || \
                name == "tr" || name == "ul" || name == "ol" || \
                name == "table" || name == "blockquote" || \
                name == "pre" || name == "body" || name == "html") {
                printf "\n%s", decode(rest); next
            }
            if (name == "td" || name == "th") {
                printf "  %s", decode(rest); next
            }
            printf "%s", decode(rest)
        }
        END { printf "\n" }
    ' "$1" |
    LC_ALL=C awk '
        # Collapse 3+ blank lines to one, drop leading blanks.
        { sub(/\r$/, ""); sub(/[ \t]+$/, "") }
        /^[ \t]*$/ { blank++; if (started && blank == 1) print ""; next }
        { blank = 0; started = 1; print }
    ' >"$2"
}

text_to_ps_builtin() {
    # $1 = Latin-1 text, $2 = PostScript output, $3 = font name
    # (default DejaVuSans, present in EasyOS; Courier/NimbusMonoPS
    # are NOT - gs 10.05.1 there gives invalidfont for them and
    # pdfwrite then writes a blank page), $4 = latin1|plain.
    # 9pt on A4, word wrap at 95 chars, long words split. Bytes
    # above 126 are octal escapes. In latin1 mode the font is
    # re-encoded to ISOLatin1Encoding (matching the input) so
    # a-umlaut/o-umlaut print right; the copied dict also gets
    # a new /FontName (and loses /UniqueID) so pdfwrite embeds
    # the subset instead of treating it as a base-14 font a
    # viewer may not substitute. Plain mode uses the font as
    # found, for fonts whose dict cannot be re-encoded.
    LC_ALL=C awk -v font="${3:-DejaVuSans}" -v mode="${4:-latin1}" '
        BEGIN {
            print "%!PS-Adobe-3.0"
            print "%%BoundingBox: 0 0 595 842"
            print "%%DocumentMedia: A4 595 842 0 () ()"
            print "%%Pages: (atend)"
            if (mode == "plain") {
                print "/F /" font " findfont 9 scalefont def"
            } else {
                print "/" font " findfont dup length dict begin"
                print "  {1 index dup /FID eq exch /UniqueID eq or"
                print "     {pop pop} {def} ifelse} forall"
                print "  /FontName /NoteCaseLatin1 def"
                print "  /Encoding ISOLatin1Encoding def"
                print "  currentdict end"
                print "/NoteCaseLatin1 exch definefont pop"
                print "/F /NoteCaseLatin1 findfont 9 scalefont def"
            }
            print "<< /PageSize [595 842] >> setpagedevice"
            page = 0; y = 0
            for (i = 128; i < 256; i++)
                octal[sprintf("%c", i)] = sprintf("\\%03o", i)
        }
        function newpage() {
            if (page > 0) print "showpage"
            page++; y = 800
            print "%%Page: " page " " page
            # Default matrix/clip/colour, then black text:
            # nothing inherited can move the text off the page
            # or paint it white.
            print "initgraphics"
            print "0 setgray"
            print "F setfont"
        }
        function esc(t,   out, i, c) {
            out = ""
            for (i = 1; i <= length(t); i++) {
                c = substr(t, i, 1)
                if (c == "\\") out = out "\\\\"
                else if (c == "(") out = out "\\("
                else if (c == ")") out = out "\\)"
                else if (c ~ /[ -~]/) out = out c
                else out = out octal[c]
            }
            return out
        }
        function emit(t) {
            if (y < 48) newpage()
            printf "42 %d moveto (%s) show\n", y, esc(t)
            y -= 12
        }
        function wrap(line,   n, words, i, cur, w) {
            gsub(/\t/, "    ", line)
            if (line ~ /^[ ]*$/) { emit(""); return }
            n = split(line, words, / +/)
            cur = ""
            for (i = 1; i <= n; i++) {
                w = words[i]
                while (length(w) > 95) {
                    if (cur != "") { emit(cur); cur = "" }
                    emit(substr(w, 1, 95)); w = substr(w, 96)
                }
                if (cur == "") cur = w
                else if (length(cur) + 1 + length(w) <= 95) cur = cur " " w
                else { emit(cur); cur = w }
            }
            if (cur != "") emit(cur)
        }
        { if (page == 0) newpage(); wrap($0) }
        END {
            if (page == 0) newpage()
            print "showpage"
            print "%%Pages: " page
            print "%%EOF"
        }
    ' "$1" >"$2"
}

# pdf_has_text FILE: verify the produced PDF really shows the
# document text, in three ways. Size/%PDF alone proved nothing:
# a 2456-byte PDF with text txtwrite could read still showed a
# blank page in the viewer.
#   1. txtwrite reads real text back; an excerpt is logged.
#   2. Words from the extracted document text are found in
#      that read-back text (not just any non-whitespace).
#   3. The bbox device renders the PDF and must report an ink
#      box inside the A4 page - this catches text drawn
#      off-page, in white, clipped away or with glyphs that
#      do not render at all.
# Only then may the PDF replace the previous one.
pdf_has_text() {
    VERIFY="$WORK/verify.txt"
    rm -f "$VERIFY"
    $TIMEOUT "$GS" -dBATCH -dNOPAUSE -dSAFER $GS_FONT_ARG \
        -sDEVICE=txtwrite -sOutputFile="$VERIFY" "$1" >>"$LOG" 2>&1
    VSTATUS=$?
    log "gs verify: txtwrite exit=$VSTATUS text_bytes=$(file_size "$VERIFY")"
    if [ "$VSTATUS" -ne 0 ]; then
        log "gs verify: txtwrite failed, PDF not accepted"
        return 1
    fi
    if [ ! -s "$VERIFY" ] ||
       ! LC_ALL=C grep -q '[^[:space:]]' "$VERIFY"; then
        log "gs verify: no text read back from PDF"
        return 1
    fi
    EXCERPT="$(head -c 600 "$VERIFY" 2>/dev/null |
        LC_ALL=C tr -c '[:print:]\n' '.' |
        LC_ALL=C tr '\n' ' ' | cut -c 1-240)"
    log "gs verify: txtwrite excerpt: $EXCERPT"
    # Word match against the extracted text ($TXT1, Latin-1).
    if [ -n "$TXT1" ] && [ -s "$TXT1" ]; then
        WORDS="$(LC_ALL=C tr -cs 'A-Za-z' '\n' <"$TXT1" |
            LC_ALL=C awk 'length($0) >= 3 && !seen[$0]++' |
            head -n 5)"
        TOTAL=0; FOUND=0
        for W in $WORDS; do
            TOTAL=$((TOTAL + 1))
            if LC_ALL=C grep -qF "$W" "$VERIFY"; then
                FOUND=$((FOUND + 1))
            fi
        done
        log "gs verify: document words found in PDF: $FOUND/$TOTAL"
        if [ "$TOTAL" -gt 0 ] && [ "$FOUND" -eq 0 ]; then
            log "gs verify: PDF text does not match the document"
            return 1
        fi
    fi
    # Ink box: bbox writes %%BoundingBox to stderr.
    BBOX_OUT="$WORK/verify.bbox"
    rm -f "$BBOX_OUT"
    $TIMEOUT "$GS" -dBATCH -dNOPAUSE -dSAFER $GS_FONT_ARG \
        -sDEVICE=bbox -sOutputFile=- "$1" >"$BBOX_OUT" 2>&1
    BSTATUS=$?
    BBOX_LINE="$(grep '^%%BoundingBox:' "$BBOX_OUT" 2>/dev/null |
        head -n 1)"
    log "gs verify: bbox exit=$BSTATUS $BBOX_LINE"
    if [ "$BSTATUS" -ne 0 ]; then
        log "gs verify: bbox rendering failed, PDF not accepted"
        return 1
    fi
    # Require a real ink area roughly inside A4 (595x842 pt).
    printf '%s\n' "$BBOX_LINE" | LC_ALL=C awk '
        /^%%BoundingBox:/ {
            llx = $2; lly = $3; urx = $4; ury = $5
            if (urx - llx >= 10 && ury - lly >= 5 &&
                llx >= -20 && lly >= -20 &&
                urx <= 620 && ury <= 870) ok = 1
        }
        END { exit(ok ? 0 : 1) }'
    if [ $? -ne 0 ]; then
        log "gs verify: no visible ink inside the page (blank/off-page/white text)"
        return 1
    fi
    return 0
}

# Font for the Ghostscript path. EasyOS gs 10.05.1 has no
# Courier/NimbusMonoPS (invalidfont, blank PDF), but DejaVu
# Sans is installed. Find the font file on disk, map it in a
# Fontmap in the staging dir, pass every font dir as
# -sFONTPATH, and probe each candidate with gs itself: only a
# font that really renders a test string is used. Sets
# GS_FONT and GS_FONT_ARG; returns 1 if no font works.
GS_FONT_ARG=""
GS_FONT=""
find_gs_font() {
    FONT_FILES=""
    for D in /usr/share/fonts /usr/local/share/fonts \
             /usr/share/ghostscript/fonts \
             /usr/local/share/ghostscript/fonts; do
        [ -d "$D" ] || continue
        FOUND="$(find "$D" -type f \( -iname '*.ttf' -o \
            -iname '*.otf' -o -iname '*.pfb' -o \
            -iname '*.pfa' \) 2>/dev/null | head -n 200)"
        [ -n "$FOUND" ] && FONT_FILES="$FONT_FILES
$FOUND"
    done
    log "gs font files found: $(printf '%s\n' "$FONT_FILES" | grep -c . )"
    printf '%s\n' "$FONT_FILES" | head -n 20 |
        while IFS= read -r F; do
            [ -n "$F" ] && log "gs font file: $F"
        done
    # Prefer DejaVu Sans, then other DejaVu/Liberation/Noto.
    CHOSEN=""
    for PAT in '/DejaVuSans\.ttf$' '/DejaVuSans[^/]*\.ttf$' \
               '/DejaVu[^/]*\.ttf$' '/LiberationSans[^/]*\.ttf$' \
               '/NotoSans[^/]*\.ttf$' '\.ttf$' '\.otf$'; do
        CHOSEN="$(printf '%s\n' "$FONT_FILES" |
            grep -i "$PAT" | head -n 1)"
        [ -n "$CHOSEN" ] && break
    done
    # FONTPATH: staging dir (Fontmap) + every font dir found.
    DIRS="$(printf '%s\n' "$FONT_FILES" |
        sed -n 's|\(.*\)/[^/]*$|\1|p' | sort -u |
        tr '\n' ':' | sed 's/:$//')"
    if [ -n "$DIRS" ]; then
        GS_FONT_ARG="-sFONTPATH=$WORK:$DIRS"
    else
        GS_FONT_ARG="-sFONTPATH=$WORK"
    fi
    if [ -n "$CHOSEN" ]; then
        BASE="$(basename "$CHOSEN")"
        {
            printf '/DejaVuSans (%s) ;\n' "$BASE"
            printf '/NoteCaseFont (%s) ;\n' "$BASE"
        } >"$WORK/Fontmap"
        log "gs font chosen file: $CHOSEN (Fontmap in $WORK)"
    else
        log "gs font: no font file found on disk, probing built-in names only"
    fi
    for CAND in DejaVuSans NoteCaseFont DejaVuSansMono \
                LiberationSans LiberationMono NotoSans \
                NimbusSans Helvetica Courier; do
        PROBE="$WORK/font-probe.out"
        $TIMEOUT "$GS" -dBATCH -dNOPAUSE -dSAFER $GS_FONT_ARG \
            -sDEVICE=nullpage \
            -c "/$CAND findfont 9 scalefont setfont 42 800 moveto (Test) show showpage" \
            >"$PROBE" 2>&1
        PSTATUS=$?
        if [ "$PSTATUS" -eq 0 ] &&
           ! grep -qi 'invalidfont\|error' "$PROBE"; then
            GS_FONT="$CAND"
            log "gs font probe ok: /$CAND (exit=$PSTATUS)"
            return 0
        fi
        log "gs font probe failed: /$CAND exit=$PSTATUS $(head -n 2 "$PROBE" | tr '\n' ' ')"
    done
    GS_FONT=""
    log "gs font: no usable font found, Ghostscript fallback cannot render text"
    return 1
}

try_gs() {
    ATTEMPT=$((ATTEMPT + 1))
    GS="${NOTECASE_PDF_GS:-gs}"
    if ! command -v "$GS" >/dev/null 2>&1 && [ ! -x "$GS" ]; then
        log "attempt $ATTEMPT: ghostscript not found ($GS)"
        return 1
    fi
    if command -v timeout >/dev/null 2>&1; then
        TIMEOUT="timeout 60"
    else
        TIMEOUT=""
    fi
    TXT="$WORK/input.txt"
    TXT1="$WORK/input-latin1.txt"
    PS="$WORK/input.ps"
    OUT="$WORK/output.gs.pdf"
    rm -f "$OUT" "$PS" "$TXT" "$TXT1"
    log "gs tools: gs=$GS version=$($GS --version 2>/dev/null | head -n 1) awk=$(command -v awk 2>/dev/null) iconv=$(command -v iconv 2>/dev/null || echo none) enscript=$(command -v enscript 2>/dev/null || echo none) a2ps=$(command -v a2ps 2>/dev/null || echo none)"
    log "gs stage: html_bytes=$(file_size "$WORK/input.html")"
    html_to_text "$WORK/input.html" "$TXT" 2>>"$LOG"
    log "gs stage: txt_bytes=$(file_size "$TXT") txt_lines=$(wc -l <"$TXT" 2>/dev/null | tr -d ' ')"
    if [ ! -s "$TXT" ] || ! LC_ALL=C grep -q '[^[:space:]]' "$TXT"; then
        log "gs stage: extracted text is empty, not running gs; previous PDF preserved"
        return 1
    fi
    # PostScript fonts here are Latin-1; convert UTF-8
    # (a-umlaut etc.) when iconv is present, transliterating
    # anything outside Latin-1 instead of failing. An empty
    # iconv result never replaces the text.
    ICONV_USED="copy"
    if command -v iconv >/dev/null 2>&1; then
        if iconv -f UTF-8 -t ISO-8859-1//TRANSLIT "$TXT" >"$TXT1" 2>>"$LOG" &&
           [ -s "$TXT1" ]; then
            ICONV_USED="iconv-translit"
        elif iconv -c -f UTF-8 -t ISO-8859-1 "$TXT" >"$TXT1" 2>>"$LOG" &&
             [ -s "$TXT1" ]; then
            ICONV_USED="iconv-c"
        else
            cp "$TXT" "$TXT1"
        fi
    else
        cp "$TXT" "$TXT1"
    fi
    log "gs stage: latin1_bytes=$(file_size "$TXT1") via=$ICONV_USED"
    if [ ! -s "$TXT1" ] || ! LC_ALL=C grep -q '[^[:space:]]' "$TXT1"; then
        log "gs stage: Latin-1 text is empty, not running gs; previous PDF preserved"
        return 1
    fi
    if ! find_gs_font; then
        log "gs stage: no usable font, not running pdfwrite; previous PDF preserved"
        return 1
    fi
    log "gs stage: using font /$GS_FONT"
    # Built-in generator first (fully under our control, with
    # the probed DejaVu Sans), plain-font variant next, then
    # enscript/a2ps. Each maker's PDF must pass pdf_has_text;
    # a blank result falls through to the next maker instead of
    # being installed.
    MAKERS="builtin builtin-plain enscript a2ps"
    [ -n "$NOTECASE_PDF_PS_MAKER" ] && MAKERS="$NOTECASE_PDF_PS_MAKER"
    for MAKER in $MAKERS; do
        rm -f "$PS" "$OUT"
        MAKER_STATUS=0
        case "$MAKER" in
            builtin)
                text_to_ps_builtin "$TXT1" "$PS" "$GS_FONT" latin1 2>>"$LOG"
                MAKER_STATUS=$?
                ;;
            builtin-plain)
                text_to_ps_builtin "$TXT1" "$PS" "$GS_FONT" plain 2>>"$LOG"
                MAKER_STATUS=$?
                ;;
            enscript)
                if ! command -v enscript >/dev/null 2>&1; then
                    log "gs maker enscript: not installed, skipping"
                    continue
                fi
                # Minimal options only: EasyOS enscript rejects
                # --word-wrap/--encoding (unknown option).
                enscript -B -p "$PS" "$TXT1" >>"$LOG" 2>&1
                MAKER_STATUS=$?
                ;;
            a2ps)
                if ! command -v a2ps >/dev/null 2>&1; then
                    log "gs maker a2ps: not installed, skipping"
                    continue
                fi
                a2ps -B -o "$PS" "$TXT1" >>"$LOG" 2>&1
                MAKER_STATUS=$?
                ;;
            *)
                log "gs maker $MAKER: unknown, skipping"
                continue
                ;;
        esac
        if [ "$MAKER_STATUS" -ne 0 ]; then
            log "gs maker $MAKER: exit=$MAKER_STATUS, trying next maker"
            continue
        fi
        SHOWS=0
        [ -f "$PS" ] && SHOWS="$(grep -c ') show' "$PS" 2>/dev/null | tr -d ' ')"
        log "gs stage: maker=$MAKER ps_bytes=$(file_size "$PS") ps_show_lines=$SHOWS"
        if [ ! -s "$PS" ]; then
            log "gs maker $MAKER: no PostScript produced, trying next maker"
            continue
        fi
        log "attempt $ATTEMPT: $GS pdfwrite ps=$MAKER out=$OUT"
        $TIMEOUT "$GS" -dBATCH -dNOPAUSE -dSAFER $GS_FONT_ARG \
            -sDEVICE=pdfwrite -dCompatibilityLevel=1.4 \
            -dEmbedAllFonts=true -dSubsetFonts=true \
            -dAutoRotatePages=/None \
            -sOutputFile="$OUT" "$PS" >>"$LOG" 2>&1
        STATUS=$?
        log "attempt $ATTEMPT: maker=$MAKER exit=$STATUS pdf_bytes=$(file_size "$OUT")"
        # A non-zero gs exit is failure even if a PDF file was
        # written: with a missing font gs exits 1 after writing
        # a blank 2456-byte PDF whose text txtwrite can still
        # read back. Never report success on exit != 0.
        if [ "$STATUS" -ne 0 ]; then
            log "gs maker $MAKER: gs exit=$STATUS, not installing its PDF; trying next maker"
            rm -f "$OUT"
            continue
        fi
        if ! pdf_ok "$OUT"; then
            log "gs maker $MAKER: PDF missing or invalid, trying next maker"
            rm -f "$OUT"
            continue
        fi
        if ! pdf_has_text "$OUT"; then
            log "gs maker $MAKER: PDF has no readable text (blank page), not installing; trying next maker"
            rm -f "$OUT"
            continue
        fi
        if install_pdf "$OUT"; then
            return 0
        fi
        log "gs maker $MAKER: verified PDF could not be installed"
        rm -f "$OUT"
    done
    log "attempt $ATTEMPT: ghostscript fallback failed with all makers"
    return 1
}

log "=== PDF export: $ABS -> $PDF (candidates:$CANDIDATES force_gs=${NOTECASE_PDF_FORCE_GS:-0})"
log "script=$0 uid=$(id -u) work=$WORK"
ls -l "$0" >>"$LOG" 2>&1
log "inherited XDG_RUNTIME_DIR=${XDG_RUNTIME_DIR:-} XDG_CACHE_HOME=${XDG_CACHE_HOME:-} XDG_CONFIG_HOME=${XDG_CONFIG_HOME:-} DISPLAY=${DISPLAY:-}"

# Round 1: current headless mode, no header/footer.
# Round 2: plain --headless and the old header flag spelling, in
# case this Chromium build wants those instead.
if [ "$NOTECASE_PDF_FORCE_GS" = "1" ]; then
    log "NOTECASE_PDF_FORCE_GS=1, skipping Chromium"
    if try_gs; then
        SIZE="$(wc -c <"$PDF" | tr -d ' ')"
        log "success (ghostscript, forced): $PDF ($SIZE bytes)"
        notify "PDF created with Ghostscript fallback (text only, formatting/images omitted) ($SIZE bytes):\n$PDF" dialog-information
        exit 0
    fi
elif [ -z "$CANDIDATES" ]; then
    log "no Chromium/Chrome found, trying Ghostscript fallback"
else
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
fi

if [ "$NOTECASE_PDF_FORCE_GS" != "1" ]; then
    log "Chromium attempts done, trying Ghostscript fallback"
    if try_gs; then
        SIZE="$(wc -c <"$PDF" | tr -d ' ')"
        log "success (ghostscript fallback): $PDF ($SIZE bytes)"
        notify "PDF created with Ghostscript fallback (text only, formatting/images omitted) ($SIZE bytes):\n$PDF" dialog-information
        exit 0
    fi
fi

log "all attempts failed"
TAIL="$(tail -n 8 "$LOG" 2>/dev/null)"
if [ -f "$PDF" ]; then
    KEPT="\nPrevious PDF left unchanged:\n$PDF"
else
    KEPT=""
fi
notify "PDF export failed after $ATTEMPT attempts.\nHTML file kept:\n$ABS$KEPT\nLog: $LOG\n$TAIL" dialog-error
exit 1
