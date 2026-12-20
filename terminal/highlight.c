/*
 * MobaXterm-style network / switch syntax highlighting for PuTTY & Plink.
 *
 * Applies vivid dark-background RGB colours during terminal rendering
 * without modifying the underlying terminal buffer (copy/paste stays clean)
 * and without overriding text that already has explicit ANSI/truecolour.
 *
 * Supports optional external configuration via `highlight.conf` located in
 * the same directory as putty.exe / plink.exe so colours, keywords,
 * phrases, line prefixes, and interface prefixes can be customized without
 * recompiling the executable.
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
#include <stdlib.h>
#include <string.h>

#include "putty.h"
#include "terminal/terminal.h"
#include "terminal/highlight.h"

/* MobaXterm-inspired dark-background RGB palette (overridable via highlight.conf) */
typedef struct {
    unsigned char r, g, b;
    bool bold;
} hl_style;

static hl_style HL_GREEN   = {  80, 250, 123, true  }; /* UP, active, ok, connected */
static hl_style HL_RED     = { 255,  85,  85, true  }; /* DOWN, *down, error, fail */
static hl_style HL_YELLOW  = { 255, 200,  80, false }; /* warning, standby, half, adm */
static hl_style HL_CYAN    = {   0, 220, 255, false }; /* IPv4 / CIDR */
static hl_style HL_MAGENTA = { 220, 130, 255, false }; /* MAC / IPv6 */
static hl_style HL_BLUE    = { 110, 195, 255, false }; /* Interfaces / VLANs */
static hl_style HL_INFO    = { 161, 195, 232, false }; /* Info: lines */

/* Dynamic user rules loaded from highlight.conf */
#define MAX_CUSTOM_RULES 512

typedef struct {
    char *text;
    hl_style *style;
} hl_custom_rule;

static hl_custom_rule custom_line_prefixes[MAX_CUSTOM_RULES];
static int n_custom_line_prefixes = 0;

static hl_custom_rule custom_phrases[MAX_CUSTOM_RULES];
static int n_custom_phrases = 0;

static hl_custom_rule custom_keywords[MAX_CUSTOM_RULES];
static int n_custom_keywords = 0;

static char *custom_ifaces[MAX_CUSTOM_RULES];
static int n_custom_ifaces = 0;

static bool config_loaded = false;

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

static bool strcasecmp_ascii(const char *a, const char *b)
{
    size_t la = strlen(a), lb = strlen(b);
    return la == lb && strncasecmp_ascii(a, b, la);
}

static char *hl_strdup(const char *s)
{
    size_t len = strlen(s);
    char *copy = snewn(len + 1, char);
    memcpy(copy, s, len + 1);
    return copy;
}

static hl_style *resolve_color_name(const char *name)
{
    if (strcasecmp_ascii(name, "green"))   return &HL_GREEN;
    if (strcasecmp_ascii(name, "red"))     return &HL_RED;
    if (strcasecmp_ascii(name, "yellow"))  return &HL_YELLOW;
    if (strcasecmp_ascii(name, "cyan"))    return &HL_CYAN;
    if (strcasecmp_ascii(name, "magenta")) return &HL_MAGENTA;
    if (strcasecmp_ascii(name, "blue"))    return &HL_BLUE;
    if (strcasecmp_ascii(name, "info"))    return &HL_INFO;
    return NULL;
}

static char *trim_whitespace(char *s)
{
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')
        s++;
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' ||
                       s[len - 1] == '\r' || s[len - 1] == '\n')) {
        s[--len] = '\0';
    }
    return s;
}

static char *strip_quotes(char *s)
{
    size_t len = strlen(s);
    if (len >= 2 && s[0] == '"' && s[len - 1] == '"') {
        s[len - 1] = '\0';
        return s + 1;
    }
    return s;
}

/*
 * Load optional external rules from `highlight.conf` next to the executable
 * (or in the current working directory as fallback).
 */
static void load_highlight_config_once(void)
{
    if (config_loaded)
        return;
    config_loaded = true;

    FILE *fp = NULL;

#ifdef _WIN32
    char exe_path[MAX_PATH];
    DWORD n = GetModuleFileNameA(NULL, exe_path, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        char *slash = strrchr(exe_path, '\\');
        if (slash) {
            size_t dirlen = (size_t)(slash - exe_path + 1);
            if (dirlen + sizeof("highlight.conf") <= MAX_PATH) {
                memcpy(exe_path + dirlen, "highlight.conf",
                       sizeof("highlight.conf"));
                fp = fopen(exe_path, "r");
            }
        }
    }
#endif

    if (!fp)
        fp = fopen("highlight.conf", "r");
    if (!fp)
        return;

    enum {
        SEC_NONE,
        SEC_COLORS,
        SEC_LINE_PREFIX,
        SEC_PHRASES,
        SEC_KEYWORDS,
        SEC_INTERFACES
    } section = SEC_NONE;

    char buf[512];
    while (fgets(buf, sizeof(buf), fp)) {
        char *line = trim_whitespace(buf);
        if (line[0] == '\0' || line[0] == '#' || line[0] == ';')
            continue;

        if (line[0] == '[') {
            char *end = strchr(line, ']');
            if (!end)
                continue;
            *end = '\0';
            char *sec = trim_whitespace(line + 1);
            if (strcasecmp_ascii(sec, "colors"))           section = SEC_COLORS;
            else if (strcasecmp_ascii(sec, "line_prefix")) section = SEC_LINE_PREFIX;
            else if (strcasecmp_ascii(sec, "phrases"))     section = SEC_PHRASES;
            else if (strcasecmp_ascii(sec, "keywords"))    section = SEC_KEYWORDS;
            else if (strcasecmp_ascii(sec, "interfaces"))  section = SEC_INTERFACES;
            else                                           section = SEC_NONE;
            continue;
        }

        if (section == SEC_INTERFACES) {
            char *iface = strip_quotes(line);
            if (iface[0] != '\0' && n_custom_ifaces < MAX_CUSTOM_RULES) {
                custom_ifaces[n_custom_ifaces++] = hl_strdup(iface);
            }
            continue;
        }

        char *eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = '\0';
        char *key = strip_quotes(trim_whitespace(line));
        char *val = trim_whitespace(eq + 1);
        if (key[0] == '\0' || val[0] == '\0')
            continue;

        if (section == SEC_COLORS) {
            hl_style *target = resolve_color_name(key);
            if (!target)
                continue;
            unsigned r = 0, g = 0, b = 0;
            char extra[32] = { 0 };
            int parsed = sscanf(val, "%u , %u , %u , %31s", &r, &g, &b, extra);
            if (parsed >= 3 && r <= 255 && g <= 255 && b <= 255) {
                target->r = (unsigned char)r;
                target->g = (unsigned char)g;
                target->b = (unsigned char)b;
                target->bold = (parsed >= 4 && strcasecmp_ascii(extra, "bold"));
            }
        } else {
            hl_style *st = resolve_color_name(val);
            if (!st)
                continue;
            if (section == SEC_LINE_PREFIX &&
                n_custom_line_prefixes < MAX_CUSTOM_RULES) {
                custom_line_prefixes[n_custom_line_prefixes].text = hl_strdup(key);
                custom_line_prefixes[n_custom_line_prefixes].style = st;
                n_custom_line_prefixes++;
            } else if (section == SEC_PHRASES &&
                       n_custom_phrases < MAX_CUSTOM_RULES) {
                custom_phrases[n_custom_phrases].text = hl_strdup(key);
                custom_phrases[n_custom_phrases].style = st;
                n_custom_phrases++;
            } else if (section == SEC_KEYWORDS &&
                       n_custom_keywords < MAX_CUSTOM_RULES) {
                custom_keywords[n_custom_keywords].text = hl_strdup(key);
                custom_keywords[n_custom_keywords].style = st;
                n_custom_keywords++;
            }
        }
    }

    fclose(fp);
}

/*
 * Check whether a cell is eligible for syntax highlighting:
 * - uses default foreground colour (no explicit ANSI fg)
 * - has no explicit truecolour fg
 * Note: ATTR_REVERSE (selection) is intentionally allowed so PuTTY
 * automatically inverts the highlight colour onto the selection background.
 */
static inline bool cell_eligible(const termchar *tc)
{
    if ((tc->attr & ATTR_FGMASK) != ATTR_DEFFG)
        return false;
    if (tc->truecolour.fg.enabled)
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
 * Built-in full-line prefix rules (Huawei & Cisco error/warning/info lines).
 */
typedef struct {
    const char *prefix;
    hl_style *style;
} hl_line_rule;

static const hl_line_rule builtin_line_prefixes[] = {
    { "Error:",                       &HL_RED    }, /* Huawei CLI errors */
    { "Warning:",                     &HL_YELLOW }, /* Huawei CLI warnings */
    { "Info:",                        &HL_INFO   }, /* Huawei CLI info */
    { "% ",                           &HL_RED    }, /* Cisco CLI errors (% Invalid...) */
    { "Command authorization failed", &HL_RED    }, /* Cisco AAA failure */
    { NULL, NULL }
};

/*
 * Check whether the trimmed start of a line matches a full-line prefix rule.
 * Returns the style pointer if matched, or NULL otherwise.
 */
static const hl_style *match_full_line_prefix(const char *s, int len)
{
    int start = 0;
    while (start < len && (s[start] == ' ' || s[start] == '\t'))
        start++;
    if (start >= len)
        return NULL;

    /* Check user-configured line prefixes first */
    for (int i = 0; i < n_custom_line_prefixes; i++) {
        size_t plen = strlen(custom_line_prefixes[i].text);
        if (start + (int)plen <= len &&
            strncasecmp_ascii(s + start, custom_line_prefixes[i].text, plen)) {
            return custom_line_prefixes[i].style;
        }
    }

    /* Built-in line prefixes */
    for (int i = 0; builtin_line_prefixes[i].prefix != NULL; i++) {
        size_t plen = strlen(builtin_line_prefixes[i].prefix);
        if (start + (int)plen <= len &&
            strncasecmp_ascii(s + start, builtin_line_prefixes[i].prefix, plen)) {
            return builtin_line_prefixes[i].style;
        }
    }

    return NULL;
}

/*
 * Match Huawei "ERROR DOWN(reason)" pattern.
 */
static int match_error_down_paren(const char *s, int len, int pos)
{
    if (pos > 0 && is_word_char(s[pos - 1]))
        return 0;
    if (pos + 11 > len || !strncasecmp_ascii(s + pos, "error down(", 11))
        return 0;
    int p = pos + 11;
    while (p < len && s[p] != ')')
        p++;
    if (p < len && s[p] == ')')
        return (p + 1) - pos;
    return 0;
}

/*
 * Match "vlan <digits>" or "voice-vlan <digits>" (with space).
 */
static int match_vlan_spaced(const char *s, int len, int pos)
{
    if (pos > 0 && is_word_char(s[pos - 1]))
        return 0;

    int p = pos;
    if (p + 10 < len && strncasecmp_ascii(s + p, "voice-vlan", 10)) {
        p += 10;
    } else if (p + 4 < len && strncasecmp_ascii(s + p, "vlan", 4)) {
        p += 4;
    } else {
        return 0;
    }

    if (p >= len || s[p] != ' ')
        return 0;
    while (p < len && s[p] == ' ')
        p++;
    int dstart = p;
    while (p < len && is_ascii_digit(s[p]))
        p++;
    if (p == dstart)
        return 0;
    if (p < len && is_word_char(s[p]))
        return 0;
    return p - pos;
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
        if (p < len && is_ascii_digit(s[p]))
            return 0;
    }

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

    if (double_colons == 0 && colons < 3) {
        if (!(colons == 2 && has_alpha_hex && groups >= 3))
            return 0;
    }
    if (double_colons == 1 && groups == 0) {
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

static int match_iface_with_prefix(const char *s, int len, int pos,
                                   const char *prefix)
{
    size_t plen = strlen(prefix);
    if (pos + (int)plen >= len)
        return 0;
    if (!strncasecmp_ascii(s + pos, prefix, plen))
        return 0;

    int p = pos + (int)plen;
    if (!is_ascii_digit(s[p]))
        return 0;

    while (p < len && (is_ascii_digit(s[p]) || s[p] == '/' ||
                       s[p] == '.' || s[p] == ':')) {
        p++;
    }
    while (p > pos + (int)plen && (s[p - 1] == '.' || s[p - 1] == ':'))
        p--;

    if (p < len && is_word_char(s[p]))
        return 0;

    return p - pos;
}

static int match_interface(const char *s, int len, int pos)
{
    if (pos > 0 && (is_ascii_alnum(s[pos - 1]) || s[pos - 1] == '_' ||
                    s[pos - 1] == '-' || s[pos - 1] == '/'))
        return 0;

    /* 1. Custom interface prefixes from highlight.conf */
    for (int i = 0; i < n_custom_ifaces; i++) {
        int m = match_iface_with_prefix(s, len, pos, custom_ifaces[i]);
        if (m > 0)
            return m;
    }

    /* 2. Built-in interface prefixes */
    for (int i = 0; iface_prefixes[i] != NULL; i++) {
        int m = match_iface_with_prefix(s, len, pos, iface_prefixes[i]);
        if (m > 0)
            return m;
    }

    /* 3. Aruba AOS-CX / HPE 3-part numeric port notation: e.g. 1/1/1, 2/0/24 */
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
    hl_style *style;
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
    hl_style *style;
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

/*
 * Shared token matcher used by both terminal renderer (putty.exe) and
 * ANSI stream renderer (plink.exe).
 * Returns match length (>0) and populates *out_style if a token matches at pos.
 */
static int match_token_at(const char *s, int len, int pos, hl_style *out_style,
                          int *next_pos_on_miss)
{
    char c = s[pos];
    int mlen = 0;

    /* Huawei VRP special "*down" */
    if (c == '*' && pos + 5 <= len &&
        strncasecmp_ascii(s + pos, "*down", 5) &&
        (pos + 5 == len || !is_word_char(s[pos + 5]))) {
        *out_style = HL_RED;
        return 5;
    }

    /* Huawei "ERROR DOWN(reason)" */
    if ((c == 'e' || c == 'E') &&
        (mlen = match_error_down_paren(s, len, pos)) > 0) {
        *out_style = HL_RED;
        return mlen;
    }

    /* MAC address */
    if (is_ascii_hex(c) && (mlen = match_mac(s, len, pos)) > 0) {
        *out_style = HL_MAGENTA;
        return mlen;
    }

    /* IPv4 address (with optional /CIDR) */
    if (is_ascii_digit(c) && (mlen = match_ipv4(s, len, pos)) > 0) {
        *out_style = HL_CYAN;
        return mlen;
    }

    /* IPv6 address */
    if ((is_ascii_hex(c) || c == ':') && (mlen = match_ipv6(s, len, pos)) > 0) {
        *out_style = HL_MAGENTA;
        return mlen;
    }

    /* "vlan <num>" / "voice-vlan <num>" */
    if ((c == 'v' || c == 'V') && (mlen = match_vlan_spaced(s, len, pos)) > 0) {
        *out_style = HL_BLUE;
        return mlen;
    }

    /* Network interface (Huawei, HPE/Aruba, Cisco, custom) */
    if (is_ascii_alnum(c) && (mlen = match_interface(s, len, pos)) > 0) {
        *out_style = HL_BLUE;
        return mlen;
    }

    /* Multi-word phrases & single keywords (at word start) */
    if (is_ascii_alnum(c) && (pos == 0 || !is_word_char(s[pos - 1]))) {
        /* Custom phrases first */
        for (int i = 0; i < n_custom_phrases; i++) {
            size_t plen = strlen(custom_phrases[i].text);
            if (pos + (int)plen <= len &&
                strncasecmp_ascii(s + pos, custom_phrases[i].text, plen) &&
                (pos + (int)plen == len || !is_word_char(s[pos + plen]))) {
                *out_style = *custom_phrases[i].style;
                return (int)plen;
            }
        }

        /* Built-in phrases */
        for (int i = 0; phrases[i].phrase != NULL; i++) {
            size_t plen = strlen(phrases[i].phrase);
            if (pos + (int)plen <= len &&
                strncasecmp_ascii(s + pos, phrases[i].phrase, plen) &&
                (pos + (int)plen == len || !is_word_char(s[pos + plen]))) {
                *out_style = *phrases[i].style;
                return (int)plen;
            }
        }

        int wend = pos;
        while (wend < len && is_word_char(s[wend]))
            wend++;
        int wlen = wend - pos;

        /* Custom keywords first (allows overriding built-ins) */
        for (int i = 0; i < n_custom_keywords; i++) {
            size_t klen = strlen(custom_keywords[i].text);
            if ((int)klen == wlen &&
                strncasecmp_ascii(s + pos, custom_keywords[i].text, klen)) {
                *out_style = *custom_keywords[i].style;
                return wlen;
            }
        }

        /* Built-in keywords */
        for (int i = 0; keywords[i].word != NULL; i++) {
            size_t klen = strlen(keywords[i].word);
            if ((int)klen == wlen &&
                strncasecmp_ascii(s + pos, keywords[i].word, klen)) {
                *out_style = *keywords[i].style;
                return wlen;
            }
        }

        if (next_pos_on_miss)
            *next_pos_on_miss = wend;
        return 0;
    }

    return 0;
}

void term_syntax_highlight_line(termchar *line, int cols)
{
    if (!line || cols <= 0)
        return;

    load_highlight_config_once();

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

    /* Check full-line error/warning/info prefix first */
    const hl_style *line_style = match_full_line_prefix(s, cols);
    if (line_style) {
        apply_style(line, 0, cols, *line_style);
        if (s != stack_buf)
            sfree(s);
        return;
    }

    int pos = 0;
    while (pos < cols) {
        if (s[pos] == ' ') {
            pos++;
            continue;
        }

        hl_style style = { 0, 0, 0, false };
        int next_pos = pos + 1;
        int mlen = match_token_at(s, cols, pos, &style, &next_pos);
        if (mlen > 0) {
            apply_style(line, pos, mlen, style);
            pos += mlen;
        } else {
            pos = next_pos;
        }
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
 * Highlight a single plain-text line (no ESC or newline inside) and write to `bs`.
 */
static void ansi_highlight_line(BinarySink *bs, const char *s, int len)
{
    const hl_style *line_style = match_full_line_prefix(s, len);
    if (line_style) {
        ansi_emit_styled(bs, s, len, *line_style);
        return;
    }

    int pos = 0;
    int plain_start = 0;

    while (pos < len) {
        if (s[pos] == ' ') {
            pos++;
            continue;
        }

        hl_style style = { 0, 0, 0, false };
        int next_pos = pos + 1;
        int mlen = match_token_at(s, len, pos, &style, &next_pos);
        if (mlen > 0) {
            if (pos > plain_start)
                put_data(bs, s + plain_start, (size_t)(pos - plain_start));
            ansi_emit_styled(bs, s + pos, mlen, style);
            pos += mlen;
            plain_start = pos;
        } else {
            pos = next_pos;
        }
    }

    if (len > plain_start)
        put_data(bs, s + plain_start, (size_t)(len - plain_start));
}

/*
 * Split plain-text segment on CR/LF boundaries so full-line prefixes work
 * properly in plink.exe output as well.
 */
static void ansi_highlight_segment(BinarySink *bs, const char *s, int len)
{
    int pos = 0;
    while (pos < len) {
        int line_start = pos;
        while (pos < len && s[pos] != '\r' && s[pos] != '\n')
            pos++;
        if (pos > line_start)
            ansi_highlight_line(bs, s + line_start, pos - line_start);
        int nl_start = pos;
        while (pos < len && (s[pos] == '\r' || s[pos] == '\n'))
            pos++;
        if (pos > nl_start)
            put_data(bs, s + nl_start, (size_t)(pos - nl_start));
    }
}

void ansi_syntax_highlight_write(BinarySink *bs, const char *data, size_t len)
{
    if (!data || len == 0)
        return;

    load_highlight_config_once();

    /*
     * Track whether remote output has set a non-default ANSI SGR colour so
     * we don't clobber explicit colours from Linux tools (ls, vim, etc.).
     */
    static bool in_remote_colour = false;

    size_t i = 0;
    size_t seg_start = 0;

    while (i < len) {
        if ((unsigned char)data[i] == 0x1B) {
            if (i > seg_start) {
                if (in_remote_colour)
                    put_data(bs, data + seg_start, i - seg_start);
                else
                    ansi_highlight_segment(bs, data + seg_start,
                                           (int)(i - seg_start));
            }

            size_t esc_start = i;
            i++;
            if (i < len && data[i] == '[') {
                i++;
                size_t param_start = i;
                while (i < len && !((unsigned char)data[i] >= 0x40 &&
                                    (unsigned char)data[i] <= 0x7E)) {
                    i++;
                }
                if (i < len) {
                    if (data[i] == 'm') {
                        size_t plen = i - param_start;
                        if (plen == 0 || (plen == 1 && data[param_start] == '0'))
                            in_remote_colour = false;
                        else
                            in_remote_colour = true;
                    }
                    i++;
                }
            } else if (i < len && data[i] == ']') {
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
