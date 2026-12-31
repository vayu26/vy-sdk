/* vk_time.h -- dates and times of day for the Essentials apps: civil dates from a count of milliseconds and back,
 * weekdays, weeks, month lengths, and how a time reads. No libc; the same code runs in an app and in its host test.
 *
 * "Local ms" is UTC ms since 1970 plus the zone's offset: a local time laid on the same scale, so that a day is
 * 86400000 of them and midnight is where they divide evenly. The zone comes from the system (vy_guest_time.h:
 * tz_min); nothing here knows a zone. Dates are proleptic Gregorian (Howard Hinnant's algorithms, as
 * kernel/stdlib/vy_time.c). */
#ifndef VK_TIME_H
#define VK_TIME_H

#include <stdint.h>

#define VK_DAY_MS    86400000ll
#define VK_HOUR_MS   3600000ll
#define VK_MIN_MS    60000ll

typedef struct {
  int32_t  year;
  uint8_t  mon;      /* 1..12              */
  uint8_t  day;      /* 1..31              */
  uint8_t  hour, min, sec;
  uint8_t  wday;     /* 0 Sunday .. 6      */
  uint16_t ms;
} vk_tm_t;

static inline int64_t vk__floor_div(int64_t a, int64_t b) { int64_t q = a / b; if ((a % b) && ((a < 0) != (b < 0))) q--; return q; }

/* Days since 1970-01-01 of a date (months 1..12). */
static int64_t vk_days_from_civil(int32_t y, int m, int d) {
  y -= m <= 2;
  const int64_t era = vk__floor_div(y, 400);
  const int64_t yoe = (int64_t)y - era * 400;
  const int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}
static void vk_civil_from_days(int64_t z, int32_t* y, uint8_t* m, uint8_t* d) {
  z += 719468;
  const int64_t era = vk__floor_div(z, 146097);
  const int64_t doe = z - era * 146097;
  const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const int64_t mp = (5 * doy + 2) / 153;
  *d = (uint8_t)(doy - (153 * mp + 2) / 5 + 1);
  *m = (uint8_t)(mp < 10 ? mp + 3 : mp - 9);
  *y = (int32_t)(yoe + era * 400 + (*m <= 2));
}
/* 0 Sunday .. 6 Saturday, of a day count. */
static inline int vk_wday_of_days(int64_t days) { return (int)(((days % 7) + 11) % 7); }   /* 1970-01-01: a Thursday */
static inline int vk_wday(int32_t y, int m, int d) { return vk_wday_of_days(vk_days_from_civil(y, m, d)); }
static inline int vk_is_leap(int32_t y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }
static inline int vk_days_in_month(int32_t y, int m) {
  static const uint8_t k[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
  return m == 2 && vk_is_leap(y) ? 29 : k[(m - 1) % 12];
}
/* A count of ms (local or UTC alike) as a date and a time of day. */
static void vk_tm_from_ms(int64_t ms, vk_tm_t* t) {
  const int64_t days = vk__floor_div(ms, VK_DAY_MS);
  int64_t rem = ms - days * VK_DAY_MS;
  vk_civil_from_days(days, &t->year, &t->mon, &t->day);
  t->wday = (uint8_t)vk_wday_of_days(days);
  t->hour = (uint8_t)(rem / VK_HOUR_MS); rem %= VK_HOUR_MS;
  t->min = (uint8_t)(rem / VK_MIN_MS); rem %= VK_MIN_MS;
  t->sec = (uint8_t)(rem / 1000);
  t->ms = (uint16_t)(rem % 1000);
}
static inline int64_t vk_ms_from_civil(int32_t y, int mon, int day, int hour, int min, int sec) {
  return vk_days_from_civil(y, mon, day) * VK_DAY_MS + (int64_t)hour * VK_HOUR_MS + (int64_t)min * VK_MIN_MS + (int64_t)sec * 1000;
}
/* The ISO 8601 week of a date (1..53; weeks start on Monday, week 1 has the year's first Thursday) and, when
 * asked, the year that week belongs to. */
static int vk_iso_week(int32_t y, int m, int d, int32_t* week_year) {
  const int64_t days = vk_days_from_civil(y, m, d);
  const int wd = (vk_wday_of_days(days) + 6) % 7;            /* 0 Monday .. 6 Sunday */
  const int64_t thursday = days - wd + 3;                     /* the Thursday of this date's week */
  int32_t ty; uint8_t tm, td;
  vk_civil_from_days(thursday, &ty, &tm, &td);
  if (week_year) *week_year = ty;
  return (int)((thursday - vk_days_from_civil(ty, 1, 1)) / 7) + 1;
}

static const char* const vk_mon_name[12] = { "January", "February", "March", "April", "May", "June", "July", "August", "September",
                                              "October", "November", "December" };
static const char* const vk_mon_abbr[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
static const char* const vk_wday_name[7] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
static const char* const vk_wday_abbr[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };

static inline int vk__put(char* out, int cap, int o, const char* s) { while (*s && o < cap - 1) out[o++] = *s++; return o; }
static inline int vk__put_n(char* out, int cap, int o, unsigned v, int width) {   /* decimal, zero-padded to width */
  char tmp[12];
  int n = 0;
  do { tmp[n++] = (char)('0' + v % 10u); v /= 10u; } while (v && n < 11);
  while (n < width && n < 11) tmp[n++] = '0';
  while (n && o < cap - 1) out[o++] = tmp[--n];
  return o;
}
/* A time of day as the user reads it: "09:05" on 24 hours, "9:05" on 12 with *ampm set to "AM" / "PM" (NULL where
 * not asked; on 24 hours it is ""). Returns the length. */
static int vk_fmt_hm(char* out, int cap, int hour, int min, int h24, const char** ampm) {
  int o = 0;
  if (h24) { o = vk__put_n(out, cap, o, (unsigned)hour, 2); if (ampm) *ampm = ""; }
  else { o = vk__put_n(out, cap, o, (unsigned)((hour + 11) % 12 + 1), 1); if (ampm) *ampm = hour < 12 ? "AM" : "PM"; }
  o = vk__put(out, cap, o, ":");
  o = vk__put_n(out, cap, o, (unsigned)min, 2);
  out[o] = 0;
  return o;
}
/* ... with its "AM" / "PM" after it on 12 hours: "9:05 AM". */
static int vk_fmt_time(char* out, int cap, int hour, int min, int h24) {
  const char* ap;
  int o = vk_fmt_hm(out, cap, hour, min, h24, &ap);
  if (*ap) { o = vk__put(out, cap, o, " "); o = vk__put(out, cap, o, ap); }
  out[o] = 0;
  return o;
}
/* "Tue 1 Dec" (long: "Tuesday 1 December"), with the year when asked. */
static int vk_fmt_date(char* out, int cap, const vk_tm_t* t, int longer, int with_year) {
  int o = vk__put(out, cap, 0, longer ? vk_wday_name[t->wday % 7] : vk_wday_abbr[t->wday % 7]);
  o = vk__put(out, cap, o, " ");
  o = vk__put_n(out, cap, o, t->day, 1);
  o = vk__put(out, cap, o, " ");
  o = vk__put(out, cap, o, longer ? vk_mon_name[(t->mon + 11) % 12] : vk_mon_abbr[(t->mon + 11) % 12]);
  if (with_year) { o = vk__put(out, cap, o, " "); o = vk__put_n(out, cap, o, (unsigned)t->year, 1); }
  out[o] = 0;
  return o;
}

#endif /* VK_TIME_H */
