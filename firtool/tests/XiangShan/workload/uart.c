#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>

static void put_char(char ch) {
  *(volatile uint32_t *)0x40600004 = (unsigned char)ch;
}

static void put_number(uint64_t value, unsigned base, unsigned width) {
  char reversed[20];
  unsigned length = 0;
  do {
    reversed[length++] = "0123456789abcdef"[value % base];
    value /= base;
  } while (value);
  for (unsigned i = length; i < width; ++i)
    put_char('0');
  while (length)
    put_char(reversed[--length]);
}

/* Formats used by rocket64_mmul.c. */
int printf(const char *format, ...) {
  va_list args;
  va_start(args, format);
  while (*format) {
    if (*format != '%') {
      put_char(*format++);
      continue;
    }
    ++format;
    unsigned width = 0;
    while (*format >= '0' && *format <= '9')
      width = width * 10 + (unsigned)(*format++ - '0');
    if (*format == 'l' && format[1] == 'x') {
      put_number(va_arg(args, unsigned long), 16, width);
      format += 2;
    } else if (*format == 'u') {
      put_number(va_arg(args, unsigned), 10, width);
      ++format;
    } else if (*format == 's') {
      const char *text = va_arg(args, const char *);
      while (*text)
        put_char(*text++);
      ++format;
    } else {
      va_end(args);
      return -1;
    }
  }
  va_end(args);
  return 0;
}
