/* Text protocol formatter shared by all experiment modes. */
#include "uart.h"
#include "usb_cdc.h"
#include <stdarg.h>

/**
 * @brief  Formatted output (like printf) — mini implementation
 * @note   Custom formatter to avoid newlib vsnprintf, which
 *         unconditionally links ~7KB of float dtoa code.
 *         Supports: %d %u %x %s %c %lu %ld %lx  (no %f!)
 */
void UART_Printf(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);

    char numbuf[12];

    while (*fmt) {
        if (*fmt != '%') {
            CDC_SendByte((uint8_t)*fmt++);
            continue;
        }
        fmt++;

        /* parse 'l' flag (also ll) */
        uint8_t is_long = 0;
        while (*fmt == 'l') { is_long++; fmt++; }

        char spec = *fmt++;
        switch (spec) {
        case 'd': {
            long v;
            unsigned long uv;
            if (is_long) v = va_arg(args, long);
            else         v = va_arg(args, int);
            uv = (v < 0) ? -(unsigned long)v : (unsigned long)v;
            int i = 0;
            if (v < 0) { CDC_SendByte('-'); }
            if (uv == 0) numbuf[i++] = '0';
            while (uv) { numbuf[i++] = '0' + (uv % 10); uv /= 10; }
            while (i) CDC_SendByte((uint8_t)numbuf[--i]);
            break;
        }
        case 'u': {
            unsigned long uv = is_long ? va_arg(args, unsigned long)
                                       : va_arg(args, unsigned int);
            int i = 0;
            if (uv == 0) numbuf[i++] = '0';
            while (uv) { numbuf[i++] = '0' + (uv % 10); uv /= 10; }
            while (i) CDC_SendByte((uint8_t)numbuf[--i]);
            break;
        }
        case 'x': {
            unsigned long uv = is_long ? va_arg(args, unsigned long)
                                       : va_arg(args, unsigned int);
            int i = 0;
            if (uv == 0) numbuf[i++] = '0';
            while (uv) { int d = uv & 0xF; numbuf[i++] = (d < 10) ? ('0'+d) : ('a'+d-10); uv >>= 4; }
            while (i) CDC_SendByte((uint8_t)numbuf[--i]);
            break;
        }
        case 's': {
            const char *s = va_arg(args, const char *);
            if (s) while (*s) CDC_SendByte((uint8_t)*s++);
            break;
        }
        case 'c': {
            int c = va_arg(args, int);
            CDC_SendByte((uint8_t)c);
            break;
        }
        case '%':
            CDC_SendByte('%');
            break;
        default:
            /* unknown spec: output verbatim */
            CDC_SendByte('%');
            CDC_SendByte((uint8_t)spec);
            break;
        }
    }

    va_end(args);
}
