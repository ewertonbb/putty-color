/*
 * MobaXterm-style network / switch syntax highlighting for PuTTY terminal.
 *
 * Designed for dark backgrounds with priority support for:
 *   - Huawei (VRP)
 *   - HPE / Aruba (Comware, ArubaOS-Switch, AOS-CX)
 *   - Cisco (IOS, IOS-XE, NX-OS)
 */

#ifndef PUTTY_HIGHLIGHT_H
#define PUTTY_HIGHLIGHT_H

#include "putty.h"
#include "terminal/terminal.h"

/*
 * Scan a single rendered line of `cols` termchars and apply syntax
 * highlighting colours (via truecolour RGB foreground) to cells that
 * currently have default foreground colour and are not reversed/selected.
 */
void term_syntax_highlight_line(termchar *line, int cols);

/*
 * Scan raw text output (e.g. from plink.exe stdout) and write it to `bs`
 * with ANSI 24-bit TrueColour escape sequences (\x1b[...m) for matching
 * network/switch patterns. Existing ANSI escape sequences in `data` are
 * preserved verbatim without being overridden.
 */
void ansi_syntax_highlight_write(BinarySink *bs, const char *data, size_t len);

#endif /* PUTTY_HIGHLIGHT_H */
