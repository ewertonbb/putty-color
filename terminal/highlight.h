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
#include "terminal.h"

/*
 * Scan a single rendered line of `cols` termchars and apply syntax
 * highlighting colours (via truecolour RGB foreground) to cells that
 * currently have default foreground colour and are not reversed/selected.
 */
void term_syntax_highlight_line(termchar *line, int cols);

#endif /* PUTTY_HIGHLIGHT_H */
