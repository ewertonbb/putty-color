/*
 * MobaXterm-style network / switch syntax highlighting for PuTTY terminal.
 *
 * Applies vivid dark-background RGB colours during terminal rendering
 * without modifying the underlying terminal buffer (copy/paste stays clean)
 * and without overriding text that already has explicit ANSI/truecolour.
 *
 * Priority vendor coverage:
 *   1. Huawei (VRP)
 *   2. HPE / Aruba (Comware, ArubaOS-Switch, AOS-CX)
 *   3. Cisco (IOS, IOS-XE, NX-OS)
 */

#include <ctype.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "putty.h"
#include "terminal/terminal.h"
#include "terminal/highlight.h"

/* MobaXterm-inspired dark-background RGB palette */
typedef struct {
    unsigned char r, g, b;
    bool bold;
} hl_style;

static const hl_style HL_GREEN   = {  80, 250, 123, true  }; /* UP, active, ok, connected */
static const hl_style HL_RED     = { 255,  85,  85, true  }; /* DOWN, *down, error, fail */
static const hl_style HL_YELLOW  = { 255, 200,  80, false }; /* warning, standby, half, adm */
static const hl_style HL_CYAN    = {   0, 220, 255, false }; /* IPv4 / CIDR */
static const hl_style HL_MAGENTA = { 220, 130, 255, false }; /* MAC / IPv6 */
static const hl_style HL_BLUE    = { 110, 195, 255, false }; /* Interfaces (Huawei/HPE/Cisco) */

static inline bool is_ascii_alnum(char c)
{
    return (c >= 'a' && c <= 'z') ||
           (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9');
}

static inline bool is_ascii_digit(char c)
{
    return (c >= '0' && c <= '9');
}

static inline bool is_ascii_hex(char c)
{
    return (c >= '0' && c <= '9') ||
           (c >= 'a' && c <= 'f') ||
           (c >= 'A' && c <= 'F');
}

static inline bool is_word_char(char c)
{
    return is_ascii_alnum(c) || c == '_' || c == '-';
}

static inline char to_lower_ascii(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static bool strncasecmp_ascii(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (to_lower_ascii(a[i]) != to_lower_ascii(b[i]))
            return false;
    }
    return true;
}

/*
 * Check whether a cell is eligible for syntax highlighting:
 * - uses default foreground colour (no explicit ANSI fg)
 * - has no explicit truecolour fg
 * - is not reverse-video (e.g. text selection or cursor highlight)
 */
static inline bool cell_eligible(const termchar *tc)
{
    if ((tc->attr & ATTR_FGMASK) != ATTR_DEFFG)
        return false;
    if (tc->truecolour.fg.enabled)
        return false;
    if (tc->attr & ATTR_REVERSE)
        return false;
    return true;
}

static void apply_style(termchar *line, int start, int len, hl_style style)
{
    for (int k = start; k < start + len; k++) {
        if (!cell_eligible(&line[k]))
            continue;
        line[k].truecolour.fg.enabled = true;
        line[k].truecolour.fg.r = style.r;
        line[k].truecolour.fg.g = style.g;
        line[k].truecolour.fg.b = style.b;
        if (style.bold)
            line[k].attr |= ATTR_BOLD;
    }
}

/*
 * Match MAC addresses:
 *   - xx:xx:xx:xx:xx:xx (standard / Aruba / Linux)
 *   - xx-xx-xx-xx-xx-xx (Windows / HPE)
 *   - xxxx-xxxx-xxxx    (Huawei VRP / HPE Comware)
 *   - xxxx.xxxx.xxxx    (Cisco IOS / NX-OS)
 */
static int match_mac(const char *s, int len, int pos)
{
    if (pos > 0 && (is_ascii_alnum(s[pos - 1]) || s[pos - 1] == ':' ||
                    s[pos - 1] == '-' || s[pos - 1] == '.'))
        return 0;

    /* Format 1 & 2: xx:xx:xx:xx:xx:xx or xx-xx-xx-xx-xx-xx (17 chars) */
    if (pos + 17 <= len) {
        char sep = s[pos + 2];
        if (sep == ':' || sep == '-') {
            bool ok = true;
            for (int i = 0; i < 17; i++) {
                if (i % 3 == 2) {
                    if (s[pos + i] != sep) { ok = false; break; }
                } else {
                    if (!is_ascii_hex(s[pos + i])) { ok = false; break; }
                }
            }
            if (ok) {
                int end = pos + 17;
                if (end == len || (!is_ascii_alnum(s[end]) && s[end] != sep))
                    return 17;
            }
        }
    }

    /* Format 3 & 4: xxxx-xxxx-xxxx (Huawei/HPE) or xxxx.xxxx.xxxx (Cisco) (14 chars) */
    if (pos + 14 <= len) {
        char sep = s[pos + 4];
        if (sep == '-' || sep == '.') {
            bool ok = true;
            for (int i = 0; i < 14; i++) {
                if (i == 4 || i == 9) {
                    if (s[pos + i] != sep) { ok = false; break; }
                } else {
                    if (!is_ascii_hex(s[pos + i])) { ok = false; break; }
                }
            }
            if (ok) {
                int end = pos + 14;
                if (end == len || (!is_ascii_alnum(s[end]) && s[end] != sep))
                    return 14;
            }
        }
    }

    return 0;
}

/*
 * Match IPv4 address with optional /CIDR prefix (e.g. 10.0.0.1, 192.168.1.0/24).
 */
static int match_ipv4(const char *s, int len, int pos)
{
    if (pos > 0 && (is_ascii_alnum(s[pos - 1]) || s[pos - 1] == '.' ||
                    s[pos - 1] == '_'))
        return 0;

    int p = pos;
    for (int oct = 0; oct < 4; oct++) {
        if (oct > 0) {
            if (p >= len || s[p] != '.')
                return 0;
            p++;
        }
        int val = 0;
        int digits = 0;
        while (p < len && is_ascii_digit(s[p]) && digits < 3) {
            val = val * 10 + (s[p] - '0');
            p++;
            digits++;
        }
        if (digits == 0 || val > 255)
            return 0;
        /* Reject 4th consecutive digit in an octet */
        if (p < len && is_ascii_digit(s[p]))
            return 0;
    }

    /* Reject things like 1.2.3.4.5 */
    if (p < len && s[p] == '.')
        return 0;

    /* Optional /CIDR (0..32) */
    if (p < len && s[p] == '/') {
        int q = p + 1;
        int prefix = 0;
        int digits = 0;
        while (q < len && is_ascii_digit(s[q]) && digits < 2) {
            prefix = prefix * 10 + (s[q] - '0');
            q++;
            digits++;
        }
        if (digits > 0 && prefix <= 32 &&
            (q == len || (!is_ascii_alnum(s[q]) && s[q] != '.' && s[q] != '/'))) {
            p = q;
        }
    }

    if (p < len && (is_ascii_alnum(s[p]) || s[p] == '_'))
        return 0;

    return p - pos;
}

/*
 * Match IPv6 address (with optional /prefix), avoiding timestamps like 12:34:56.
 */
static int match_ipv6(const char *s, int len, int pos)
{
    if (pos > 0 && (is_ascii_alnum(s[pos - 1]) || s[pos - 1] == ':' ||
                    s[pos - 1] == '.'))
        return 0;

    int p = pos;
    int colons = 0;
    int double_colons = 0;
    int group_hex = 0;
    int groups = 0;
    bool has_alpha_hex = false;

    while (p < len) {
        char c = s[p];
        if (is_ascii_hex(c)) {
            if ((c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))
                has_alpha_hex = true;
            group_hex++;
            if (group_hex > 4)
                return 0;
            p++;
        } else if (c == ':') {
            if (group_hex > 0)
                groups++;
            group_hex = 0;
            colons++;
            if (p + 1 < len && s[p + 1] == ':') {
                double_colons++;
                if (double_colons > 1)
                    return 0;
                colons++;
                p += 2;
            } else {
                p++;
            }
        } else {
            break;
        }
    }
    if (group_hex > 0)
        groups++;

    /* Must have at least "::" with a group or >= 3 colons (avoids HH:MM:SS) */
    if (double_colons == 0 && colons < 3) {
        /* Allow 2 colons only if it clearly has hex letters (e.g. fe80:1:2) */
        if (!(colons == 2 && has_alpha_hex && groups >= 3))
            return 0;
    }
    if (double_colons == 1 && groups == 0) {
        /* "::" alone — only match if followed by /prefix like ::/0 */
        if (p >= len || s[p] != '/')
            return 0;
    }
    if (groups > 8)
        return 0;

    /* Optional /prefix (0..128) */
    if (p < len && s[p] == '/') {
        int q = p + 1;
        int prefix = 0;
        int digits = 0;
        while (q < len && is_ascii_digit(s[q]) && digits < 3) {
            prefix = prefix * 10 + (s[q] - '0');
            q++;
            digits++;
        }
        if (digits > 0 && prefix <= 128 && (q == len || !is_ascii_alnum(s[q]))) {
            p = q;
        }
    }

    if (p < len && is_ascii_alnum(s[p]))
        return 0;

    return p - pos;
}

/*
 * Match Huawei / HPE-Aruba / Cisco network interface names.
 */
static const char *const iface_prefixes[] = {
    /* Huawei (VRP) */
    "XGigabitEthernet",
    "GigabitEthernet",
    "MultiGE",
    "Eth-Trunk",
    "Vlanif",
    "Stack-Port",
    "Wlan-Radio",
    "Wlan-Bss",
    "Bridge-if",
    "MEth",
    "400GE",
    "100GE",
    "40GE",
    "25GE",
    "10GE",
    "XGE",
    "GE",
    "FE",
    /* HPE / Aruba (Comware, ArubaOS-Switch, AOS-CX) */
    "Bridge-Aggregation",
    "Route-Aggregation",
    "Vlan-interface",
    "Ten-GigabitEthernet",
    "Twenty-FiveGigE",
    "FortyGigE",
    "HundredGigE",
    "M-GigabitEthernet",
    "BAGG",
    "RAGG",
    "Trk",
    "lag",
    /* Cisco (IOS, IOS-XE, NX-OS) */
    "TenGigabitEthernet",
    "FortyGigabitEthernet",
    "TwoGigabitEthernet",
    "FiveGigabitEthernet",
    "TwentyFiveGigE",
    "FastEthernet",
    "Port-channel",
    "Ethernet",
    "LoopBack",
    "Loopback",
    "Serial",
    "Tunnel",
    "Dialer",
    "Cellular",
    "Vlan",
    "Mgmt",
    "NULL",
    "Null",
    "BDI",
    "Nve",
    "Eth",
    "Gi",
    "Fa",
    "Te",
    "Tw",
    "Fo",
    "Hu",
    "Po",
    "Lo",
    "Vl",
    "Se",
    "Tu",
    NULL
};

static int match_interface(const char *s, int len, int pos)
{
    if (pos > 0 && (is_ascii_alnum(s[pos - 1]) || s[pos - 1] == '_' ||
                    s[pos - 1] == '-' || s[pos - 1] == '/'))
        return 0;

    /* 1. Named interface prefix + slot/port number */
    for (int i = 0; iface_prefixes[i] != NULL; i++) {
        size_t plen = strlen(iface_prefixes[i]);
        if (pos + (int)plen >= len)
            continue;
        if (!strncasecmp_ascii(s + pos, iface_prefixes[i], plen))
            continue;

        int p = pos + (int)plen;
        /* Must be immediately followed by a digit (e.g. GE0/0/1, Vlanif10, Gi1/0/24, Trk1) */
        if (!is_ascii_digit(s[p]))
            continue;

        /* Consume port/slot/subinterface specification: digits, /, ., : */
        while (p < len && (is_ascii_digit(s[p]) || s[p] == '/' ||
                           s[p] == '.' || s[p] == ':')) {
            p++;
        }
        /* Trim trailing punctuation like '.' or ':' at end of sentence */
        while (p > pos + (int)plen && (s[p - 1] == '.' || s[p - 1] == ':'))
            p--;

        if (p < len && is_word_char(s[p]))
            continue;

        return p - pos;
    }

    /* 2. Aruba AOS-CX / HPE 3-part numeric port notation: e.g. 1/1/1, 2/0/24, 1/1/1:1 */
    if (is_ascii_digit(s[pos])) {
        int p = pos;
        int parts = 0;
        bool ok = true;
        while (parts < 3) {
            int digits = 0;
            while (p < len && is_ascii_digit(s[p]) && digits < 2) {
                p++;
                digits++;
            }
            if (digits == 0 || (p < len && is_ascii_digit(s[p]))) {
                ok = false;
                break;
            }
            parts++;
            if (parts < 3) {
                if (p >= len || s[p] != '/') {
                    ok = false;
                    break;
                }
                p++;
            }
        }
        if (ok && parts == 3) {
            /* Optional breakout (:1) or subinterface (.100) */
            if (p + 1 < len && (s[p] == ':' || s[p] == '.') && is_ascii_digit(s[p + 1])) {
                p++;
                while (p < len && is_ascii_digit(s[p]))
                    p++;
            }
            if (p == len || (!is_word_char(s[p]) && s[p] != '/'))
                return p - pos;
        }
    }

    return 0;
}

/*
 * Multi-word phrases (checked before single words).
 */
typedef struct {
    const char *phrase;
    const hl_style *style;
} hl_phrase;

static const hl_phrase phrases[] = {
    { "administratively down", &HL_RED    },
    { "admin down",            &HL_RED    },
    { "err-disabled",          &HL_RED    },
    { "not connected",         &HL_RED    },
    { "link-down",             &HL_RED    },
    { "link down",             &HL_RED    },
    { "link-up",               &HL_GREEN  },
    { "link up",               &HL_GREEN  },
    { "full-duplex",           &HL_GREEN  },
    { "half-duplex",           &HL_YELLOW },
    { "access denied",         &HL_RED    },
    { "authentication failed", &HL_RED    },
    { "login failed",          &HL_RED    },
    { NULL, NULL }
};

/*
 * Single keywords (case-insensitive, whole-word matched).
 */
typedef struct {
    const char *word;
    const hl_style *style;
} hl_keyword;

static const hl_keyword keywords[] = {
    /* Green: UP / OK / Active / Forwarding / Established / Full */
    { "up",            &HL_GREEN  },
    { "connected",     &HL_GREEN  },
    { "enabled",       &HL_GREEN  },
    { "enable",        &HL_GREEN  },
    { "active",        &HL_GREEN  },
    { "established",   &HL_GREEN  },
    { "forwarding",    &HL_GREEN  },
    { "full",          &HL_GREEN  },
    { "a-full",        &HL_GREEN  },
    { "ok",            &HL_GREEN  },
    { "pass",          &HL_GREEN  },
    { "passed",        &HL_GREEN  },
    { "success",       &HL_GREEN  },
    { "succeeded",     &HL_GREEN  },
    { "online",        &HL_GREEN  },
    { "yes",           &HL_GREEN  },
    { "true",          &HL_GREEN  },
    { "permit",        &HL_GREEN  },
    { "permitted",     &HL_GREEN  },
    { "allow",         &HL_GREEN  },
    { "allowed",       &HL_GREEN  },
    { "normal",        &HL_GREEN  },
    { "ready",         &HL_GREEN  },
    { "root",          &HL_GREEN  },
    { "master",        &HL_GREEN  },
    { "1000fdx",       &HL_GREEN  },
    { "100fdx",        &HL_GREEN  },
    { "10gigfd",       &HL_GREEN  },
    { "2500fdx",       &HL_GREEN  },
    { "10000fdx",      &HL_GREEN  },

    /* Red: DOWN / Error / Disabled / Fail / Denied / Discarding / Blocking */
    { "down",          &HL_RED    },
    { "notconnect",    &HL_RED    },
    { "disconnected",  &HL_RED    },
    { "disabled",      &HL_RED    },
    { "disable",       &HL_RED    },
    { "inactive",      &HL_RED    },
    { "fail",          &HL_RED    },
    { "failed",        &HL_RED    },
    { "failure",       &HL_RED    },
    { "error",         &HL_RED    },
    { "errors",        &HL_RED    },
    { "err",           &HL_RED    },
    { "deny",          &HL_RED    },
    { "denied",        &HL_RED    },
    { "offline",       &HL_RED    },
    { "critical",      &HL_RED    },
    { "alert",         &HL_RED    },
    { "emergency",     &HL_RED    },
    { "fatal",         &HL_RED    },
    { "discarding",    &HL_RED    },
    { "blocking",      &HL_RED    },
    { "blocked",       &HL_RED    },
    { "dropped",       &HL_RED    },
    { "drop",          &HL_RED    },
    { "unreachable",   &HL_RED    },
    { "shutdown",      &HL_RED    },
    { "fault",         &HL_RED    },
    { "alarm",         &HL_RED    },
    { "invalid",       &HL_RED    },
    { "no",            &HL_RED    },
    { "false",         &HL_RED    },
    { "none",          &HL_RED    },

    /* Yellow: Warning / Standby / Intermediate states / Half-duplex */
    { "warn",          &HL_YELLOW },
    { "warning",       &HL_YELLOW },
    { "half",          &HL_YELLOW },
    { "a-half",        &HL_YELLOW },
    { "100hdx",        &HL_YELLOW },
    { "10hdx",         &HL_YELLOW },
    { "standby",       &HL_YELLOW },
    { "backup",        &HL_YELLOW },
    { "listening",     &HL_YELLOW },
    { "learning",      &HL_YELLOW },
    { "init",          &HL_YELLOW },
    { "exstart",       &HL_YELLOW },
    { "exchange",      &HL_YELLOW },
    { "loading",       &HL_YELLOW },
    { "idle",          &HL_YELLOW },
    { "timeout",       &HL_YELLOW },
    { "mismatch",      &HL_YELLOW },
    { "unknown",       &HL_YELLOW },
    { "adm",           &HL_YELLOW },
    { "altn",          &HL_YELLOW },
    { "alternate",     &HL_YELLOW },
    { "desi",          &HL_YELLOW },
    { "designated",    &HL_YELLOW },
    { "trunk",         &HL_YELLOW },
    { "hybrid",        &HL_YELLOW },
    { "access",        &HL_YELLOW },
    { "tagged",        &HL_YELLOW },
    { "untagged",      &HL_YELLOW },

    { NULL, NULL }
};

void term_syntax_highlight_line(termchar *line, int cols)
{
    if (!line || cols <= 0)
        return;

    /* Extract ASCII view of the line for fast pattern matching */
    char stack_buf[512];
    char *s = (cols < (int)sizeof(stack_buf)) ? stack_buf : snewn(cols + 1, char);

    for (int i = 0; i < cols; i++) {
        unsigned long ch = line[i].chr;
        /*
         * On Windows, unitab_line maps direct-font ASCII glyphs into
         * CSET_ACP (0xDD00) or CSET_OEMCP (0xDC00), and raw ASCII may
         * carry CSET_ASCII. Strip those charset prefixes before testing.
         */
        if (DIRECT_FONT(ch) || (ch & CSET_MASK) == CSET_ASCII)
            ch &= 0xFF;
        s[i] = (ch >= 0x20 && ch <= 0x7E) ? (char)ch : ' ';
    }
    s[cols] = '\0';

    int pos = 0;
    while (pos < cols) {
        char c = s[pos];

        /* Skip spaces quickly */
        if (c == ' ') {
            pos++;
            continue;
        }

        /* Huawei VRP special "*down" (administratively down in display int brief) */
        if (c == '*' && pos + 5 <= cols &&
            strncasecmp_ascii(s + pos, "*down", 5) &&
            (pos + 5 == cols || !is_word_char(s[pos + 5]))) {
            apply_style(line, pos, 5, HL_RED);
            pos += 5;
            continue;
        }

        /* 1. MAC address */
        if (is_ascii_hex(c)) {
            int mlen = match_mac(s, cols, pos);
            if (mlen > 0) {
                apply_style(line, pos, mlen, HL_MAGENTA);
                pos += mlen;
                continue;
            }
        }

        /* 2. IPv4 address (with optional /CIDR) */
        if (is_ascii_digit(c)) {
            int mlen = match_ipv4(s, cols, pos);
            if (mlen > 0) {
                apply_style(line, pos, mlen, HL_CYAN);
                pos += mlen;
                continue;
            }
        }

        /* 3. IPv6 address */
        if (is_ascii_hex(c) || c == ':') {
            int mlen = match_ipv6(s, cols, pos);
            if (mlen > 0) {
                apply_style(line, pos, mlen, HL_MAGENTA);
                pos += mlen;
                continue;
            }
        }

        /* 4. Network interface (Huawei, HPE/Aruba, Cisco) */
        if (is_ascii_alnum(c)) {
            int mlen = match_interface(s, cols, pos);
            if (mlen > 0) {
                apply_style(line, pos, mlen, HL_BLUE);
                pos += mlen;
                continue;
            }
        }

        /* 5. Multi-word phrases & single keywords (at word start) */
        if (is_ascii_alnum(c) && (pos == 0 || !is_word_char(s[pos - 1]))) {
            bool matched = false;

            /* Multi-word phrases first */
            for (int i = 0; phrases[i].phrase != NULL; i++) {
                size_t plen = strlen(phrases[i].phrase);
                if (pos + (int)plen <= cols &&
                    strncasecmp_ascii(s + pos, phrases[i].phrase, plen) &&
                    (pos + (int)plen == cols || !is_word_char(s[pos + plen]))) {
                    apply_style(line, pos, (int)plen, *phrases[i].style);
                    pos += (int)plen;
                    matched = true;
                    break;
                }
            }
            if (matched)
                continue;

            /* Find end of current word */
            int wend = pos;
            while (wend < cols && is_word_char(s[wend]))
                wend++;
            int wlen = wend - pos;

            for (int i = 0; keywords[i].word != NULL; i++) {
                size_t klen = strlen(keywords[i].word);
                if ((int)klen == wlen &&
                    strncasecmp_ascii(s + pos, keywords[i].word, klen)) {
                    apply_style(line, pos, wlen, *keywords[i].style);
                    break;
                }
            }

            pos = wend;
            continue;
        }

        pos++;
    }

    if (s != stack_buf)
        sfree(s);
}

/*
 * Helper for ANSI stream highlighting (plink.exe): emit a single styled
 * span using 24-bit ANSI TrueColour escape codes.
 */
static void ansi_emit_styled(BinarySink *bs, const char *s, int len,
                             hl_style style)
{
    char esc[40];
    int elen = snprintf(esc, sizeof(esc),
                        style.bold ? "\x1b[1;38;2;%u;%u;%um"
                                   : "\x1b[38;2;%u;%u;%um",
                        (unsigned)style.r, (unsigned)style.g,
                        (unsigned)style.b);
    if (elen > 0)
        put_data(bs, esc, (size_t)elen);
    put_data(bs, s, (size_t)len);
    put_data(bs, "\x1b[0m", 4);
}

/*
 * Highlight a plain-text segment (no ESC sequences inside) and write to `bs`.
 */
static void ansi_highlight_segment(BinarySink *bs, const char *s, int len)
{
    int pos = 0;
    int plain_start = 0;

    while (pos < len) {
        char c = s[pos];
        int match_len = 0;
        hl_style style = { 0, 0, 0, false };

        if (c == '*' && pos + 5 <= len &&
            strncasecmp_ascii(s + pos, "*down", 5) &&
            (pos + 5 == len || !is_word_char(s[pos + 5]))) {
            match_len = 5;
            style = HL_RED;
        } else if (is_ascii_hex(c) && (match_len = match_mac(s, len, pos)) > 0) {
            style = HL_MAGENTA;
        } else if (is_ascii_digit(c) && (match_len = match_ipv4(s, len, pos)) > 0) {
            style = HL_CYAN;
        } else if ((is_ascii_hex(c) || c == ':') &&
                   (match_len = match_ipv6(s, len, pos)) > 0) {
            style = HL_MAGENTA;
        } else if (is_ascii_alnum(c) &&
                   (match_len = match_interface(s, len, pos)) > 0) {
            style = HL_BLUE;
        } else if (is_ascii_alnum(c) && (pos == 0 || !is_word_char(s[pos - 1]))) {
            for (int i = 0; phrases[i].phrase != NULL; i++) {
                size_t plen = strlen(phrases[i].phrase);
                if (pos + (int)plen <= len &&
                    strncasecmp_ascii(s + pos, phrases[i].phrase, plen) &&
                    (pos + (int)plen == len || !is_word_char(s[pos + plen]))) {
                    match_len = (int)plen;
                    style = *phrases[i].style;
                    break;
                }
            }
            if (match_len == 0) {
                int wend = pos;
                while (wend < len && is_word_char(s[wend]))
                    wend++;
                int wlen = wend - pos;
                for (int i = 0; keywords[i].word != NULL; i++) {
                    size_t klen = strlen(keywords[i].word);
                    if ((int)klen == wlen &&
                        strncasecmp_ascii(s + pos, keywords[i].word, klen)) {
                        match_len = wlen;
                        style = *keywords[i].style;
                        break;
                    }
                }
                if (match_len == 0) {
                    pos = wend;
                    continue;
                }
            }
        }

        if (match_len > 0) {
            if (pos > plain_start)
                put_data(bs, s + plain_start, (size_t)(pos - plain_start));
            ansi_emit_styled(bs, s + pos, match_len, style);
            pos += match_len;
            plain_start = pos;
        } else {
            pos++;
        }
    }

    if (len > plain_start)
        put_data(bs, s + plain_start, (size_t)(len - plain_start));
}

void ansi_syntax_highlight_write(BinarySink *bs, const char *data, size_t len)
{
    if (!data || len == 0)
        return;

    /*
     * Track whether remote output has set a non-default ANSI SGR colour so
     * we don't clobber explicit colours from Linux tools (ls, vim, etc.).
     */
    static bool in_remote_colour = false;

    size_t i = 0;
    size_t seg_start = 0;

    while (i < len) {
        if ((unsigned char)data[i] == 0x1B) {
            /* Flush plain text before this escape sequence */
            if (i > seg_start) {
                if (in_remote_colour)
                    put_data(bs, data + seg_start, i - seg_start);
                else
                    ansi_highlight_segment(bs, data + seg_start,
                                           (int)(i - seg_start));
            }

            /* Parse and forward the escape sequence verbatim */
            size_t esc_start = i;
            i++;
            if (i < len && data[i] == '[') {
                /* CSI sequence: ESC [ params final_byte (0x40..0x7E) */
                i++;
                size_t param_start = i;
                while (i < len && !((unsigned char)data[i] >= 0x40 &&
                                    (unsigned char)data[i] <= 0x7E)) {
                    i++;
                }
                if (i < len) {
                    if (data[i] == 'm') {
                        /* SGR: reset if empty or "0" */
                        size_t plen = i - param_start;
                        if (plen == 0 || (plen == 1 && data[param_start] == '0'))
                            in_remote_colour = false;
                        else
                            in_remote_colour = true;
                    }
                    i++;
                }
            } else if (i < len && data[i] == ']') {
                /* OSC sequence: ESC ] ... (BEL or ESC \) */
                i++;
                while (i < len) {
                    if ((unsigned char)data[i] == 0x07) { i++; break; }
                    if ((unsigned char)data[i] == 0x1B && i + 1 < len &&
                        data[i + 1] == '\\') { i += 2; break; }
                    i++;
                }
            } else if (i < len) {
                i++;
            }

            put_data(bs, data + esc_start, i - esc_start);
            seg_start = i;
            continue;
        }
        i++;
    }

    if (len > seg_start) {
        if (in_remote_colour)
            put_data(bs, data + seg_start, len - seg_start);
        else
            ansi_highlight_segment(bs, data + seg_start,
                                   (int)(len - seg_start));
    }
}
