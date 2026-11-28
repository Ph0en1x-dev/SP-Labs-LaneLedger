#include "lane_text.h"
#include <stdarg.h>
#include <stdint.h>
extern int __io_putchar(int ch);
static void string(char const *s)
{
    while (*s) __io_putchar(*s++);
}
void lane_line(char const *s)
{
    string(s);__io_putchar('\n');
}
/* UART records use decimal integers, two-digit hex IDs, chars and strings. */
void lane_print(char const *format,...)
{
    va_list args;
    va_start(args,format);
    while (*format) {
        if (*format!='%') { __io_putchar(*format++);continue; }
        ++format;
        unsigned width=0;
        while (*format>='0' && *format<='9') width=width*10+(*format++-'0');
        int wide=*format=='l';
        if (wide) ++format;
        char kind=*format++;
        if (kind=='s') { string(va_arg(args,char const *));continue; }
        if (kind=='c') { __io_putchar(va_arg(args,int));continue; }
        uint32_t v;
        if (kind=='d') {
            int value=va_arg(args,int);
            v=(uint32_t)value;
            if (value<0) { __io_putchar('-');v=0U-v; }
        } else v=wide?va_arg(args,unsigned long):va_arg(args,unsigned);
        unsigned base=kind=='x'?16:10;
        char digits[10];unsigned used=0;
        do { digits[used++]="0123456789abcdef"[v%base];v/=base; } while (v);
        while (width>used) { __io_putchar('0');--width; }
        while (used) __io_putchar(digits[--used]);
    }
    va_end(args);
}
