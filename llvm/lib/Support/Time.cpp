//===- Support/Time.cpp - The calendar time of the system -----------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// sys::currentTime, utcCalendarTime and localCalendarTime (Chrono.h), apart
// from Chrono.cpp's formatting, which links the C library's strftime.
//
//===----------------------------------------------------------------------===//

#include "llvm/Support/Chrono.h"
#include <algorithm>
#include <cstdint>

#ifdef _WIN32
#include "llvm/Support/Windows/WindowsSupport.h"
#else
#include <cerrno>
#include <climits>
#endif

using namespace llvm;

#ifdef _WIN32
// The Universal C runtime's time, gmtime and localtime (ucrt/time), so that
// dates read as before without it.
namespace {
constexpr int64_t DaySeconds = 24 * 60 * 60;
constexpr int64_t YearSeconds = 365 * DaySeconds;
/// 3000-12-31 23:59:59, the last time the UCRT converts.
constexpr int64_t MaxTime = 0x793582AFFLL;
/// The day of the year before each month's first.
constexpr int DaysBefore[] = {-1,  30,  58,  89,  119, 150, 180,
                              211, 242, 272, 303, 333, 364};
constexpr int LeapDaysBefore[] = {-1,  30,  59,  90,  120, 151, 181,
                                  212, 243, 273, 304, 334, 365};

/// Whether \p Year (since 1900) is a leap year.
bool isLeapYear(int64_t Year) {
  return (Year % 4 == 0 && Year % 100 != 0) || (Year + 1900) % 400 == 0;
}

/// The leap years from 1970 up to (not including) \p Year (since 1900).
int64_t elapsedLeapYears(int64_t Year) {
  return (Year - 1) / 4 - (Year - 1) / 100 + (Year + 299) / 400 - 17;
}

bool ucrtGmtime(int64_t Time, std::tm &Result) {
  // Twelve hours before 1970 and fourteen after 3000, for localtime's zones.
  if (Time < -12 * 3600 || Time > MaxTime + 14 * 3600)
    return false;
  int64_t Rest = Time;
  int Year = int(Rest / YearSeconds) + 70;
  Rest -= int64_t(Year - 70) * YearSeconds;
  Rest -= elapsedLeapYears(Year) * DaySeconds;
  bool Leap = false;
  if (Rest < 0) {
    Rest += YearSeconds;
    --Year;
    if (isLeapYear(Year)) {
      Rest += DaySeconds;
      Leap = true;
    }
  } else if (isLeapYear(Year)) {
    Leap = true;
  }
  Result.tm_year = Year;
  Result.tm_yday = int(Rest / DaySeconds);
  Rest -= int64_t(Result.tm_yday) * DaySeconds;
  const int *Before = Leap ? LeapDaysBefore : DaysBefore;
  int Month = 1;
  while (Before[Month] < Result.tm_yday)
    ++Month;
  Result.tm_mon = --Month;
  Result.tm_mday = Result.tm_yday - Before[Month];
  Result.tm_wday = (int(Time / DaySeconds) + 4) % 7; // 1970-01-01: Thursday
  Result.tm_hour = int(Rest / 3600);
  Rest -= int64_t(Result.tm_hour) * 3600;
  Result.tm_min = int(Rest / 60);
  Result.tm_sec = int(Rest - Result.tm_min * 60);
  Result.tm_isdst = 0;
  return true;
}

/// The time zone as the UCRT's tzset reads it, once: TZ ("PST8PDT",
/// "EST-5:30") with the US daylight saving rules, else the system's zone.
struct TimeZone {
  long Bias = 8 * 3600; // The UCRT's defaults, which a failure leaves.
  bool Daylight = true;
  long DstBias = -3600;
  bool FromSystem = false;
  TIME_ZONE_INFORMATION Info = {};
};

/// The number at \p P as wcstol reads it in base 10.
long readDecimal(const wchar_t *P) {
  while (*P == L' ' || (*P >= L'\t' && *P <= L'\r'))
    ++P;
  bool Negative = *P == L'-';
  if (*P == L'-' || *P == L'+')
    ++P;
  int64_t Value = 0;
  for (; *P >= L'0' && *P <= L'9'; ++P)
    Value = std::min<int64_t>(Value * 10 + (*P - L'0'), INT32_MAX + 1LL);
  if (!Negative && Value > INT32_MAX)
    return INT32_MAX;
  return long(Negative ? -Value : Value);
}

bool isDecimalDigit(wchar_t C) { return C >= L'0' && C <= L'9'; }

TimeZone readTimeZone() {
  TimeZone Zone;
  wchar_t Env[256];
  DWORD Length = ::GetEnvironmentVariableW(L"TZ", Env, 256);
  if (Length && Length < 256) {
    const wchar_t *P = Env;
    for (int I = 0; I < 3; ++I) // The zone's name.
      if (*P)
        ++P;
    bool Negative = *P == L'-';
    if (Negative)
      ++P;
    long Bias = readDecimal(P) * 3600;
    while (*P == L'+' || isDecimalDigit(*P))
      ++P;
    if (*P == L':') {
      Bias += readDecimal(++P) * 60;
      while (isDecimalDigit(*P))
        ++P;
      if (*P == L':') {
        Bias += readDecimal(++P);
        while (isDecimalDigit(*P))
          ++P;
      }
    }
    Zone.Bias = Negative ? -Bias : Bias;
    Zone.Daylight = *P != 0; // A daylight saving zone's name follows.
    return Zone;
  }
  if (::GetTimeZoneInformation(&Zone.Info) == TIME_ZONE_ID_INVALID)
    return Zone;
  Zone.FromSystem = true;
  Zone.Bias = Zone.Info.Bias * 60;
  if (Zone.Info.StandardDate.wMonth)
    Zone.Bias += Zone.Info.StandardBias * 60;
  Zone.Daylight = Zone.Info.DaylightDate.wMonth && Zone.Info.DaylightBias;
  Zone.DstBias = Zone.Daylight
                     ? (Zone.Info.DaylightBias - Zone.Info.StandardBias) * 60
                     : 0;
  return Zone;
}

/// A daylight saving transition in a year: its day of the year and the
/// milliseconds into that day.
struct Transition {
  int Day;
  long Milliseconds;
};

/// The UCRT's cvtdate: the Week-th DayOfWeek (5: the last) of Month (1-12),
/// or with Week 0 its Date-th day.
Transition transitionDay(int Year, int Month, int Week, int DayOfWeek,
                         int Date, int Hour, int Minute, int Second,
                         int Millisecond) {
  const int *Before = isLeapYear(Year) ? LeapDaysBefore : DaysBefore;
  int Day;
  if (Week) {
    Day = 1 + Before[Month - 1];
    int MonthDay = int((Day + (Year - 70) * 365 + elapsedLeapYears(Year) + 4) %
                       7);
    if (MonthDay <= DayOfWeek)
      Day += DayOfWeek - MonthDay + (Week - 1) * 7;
    else
      Day += DayOfWeek - MonthDay + Week * 7;
    if (Week == 5 && Day > Before[Month])
      Day -= 7;
  } else {
    Day = Before[Month - 1] + Date;
  }
  return {Day, Millisecond + 1000L * (Second + 60L * (Minute + 60L * Hour))};
}

Transition transitionOf(const SYSTEMTIME &Date, int Year) {
  return transitionDay(Year, Date.wMonth, Date.wYear ? 0 : Date.wDay,
                       Date.wDayOfWeek, Date.wYear ? Date.wDay : 0, Date.wHour,
                       Date.wMinute, Date.wSecond, Date.wMilliseconds);
}

/// The UCRT's _isindst for a local standard time.
bool isDaylightTime(const TimeZone &Zone, const std::tm &Time) {
  if (!Zone.Daylight)
    return false;
  Transition Start, End;
  if (Zone.FromSystem) {
    Start = transitionOf(Zone.Info.DaylightDate, Time.tm_year);
    End = transitionOf(Zone.Info.StandardDate, Time.tm_year);
  } else if (Time.tm_year < 107) { // The US rules before 2007 and since.
    Start = transitionDay(Time.tm_year, 4, 1, 0, 0, 2, 0, 0, 0);
    End = transitionDay(Time.tm_year, 10, 5, 0, 0, 2, 0, 0, 0);
  } else {
    Start = transitionDay(Time.tm_year, 3, 2, 0, 0, 2, 0, 0, 0);
    End = transitionDay(Time.tm_year, 11, 1, 0, 0, 2, 0, 0, 0);
  }
  // The end is in daylight saving time.
  constexpr long DayMilliseconds = DaySeconds * 1000;
  End.Milliseconds += Zone.DstBias * 1000;
  if (End.Milliseconds < 0) {
    End.Milliseconds += DayMilliseconds;
    --End.Day;
  } else if (End.Milliseconds >= DayMilliseconds) {
    End.Milliseconds -= DayMilliseconds;
    ++End.Day;
  }
  if (Start.Day < End.Day) {
    if (Time.tm_yday < Start.Day || Time.tm_yday > End.Day)
      return false;
    if (Time.tm_yday > Start.Day && Time.tm_yday < End.Day)
      return true;
  } else {
    if (Time.tm_yday < End.Day || Time.tm_yday > Start.Day)
      return true;
    if (Time.tm_yday > End.Day && Time.tm_yday < Start.Day)
      return false;
  }
  long Milliseconds =
      1000L * (Time.tm_sec + 60L * Time.tm_min + 3600L * Time.tm_hour);
  if (Time.tm_yday == Start.Day)
    return Milliseconds >= Start.Milliseconds;
  return Milliseconds < End.Milliseconds;
}

bool ucrtLocaltime(int64_t Time, std::tm &Result) {
  if (Time < 0 || Time > MaxTime)
    return false;
  static const TimeZone Zone = readTimeZone();
  if (Time > 3 * DaySeconds && Time < MaxTime - 3 * DaySeconds) {
    int64_t Local = Time - Zone.Bias;
    if (!ucrtGmtime(Local, Result))
      return false;
    if (isDaylightTime(Zone, Result)) {
      if (!ucrtGmtime(Local - Zone.DstBias, Result))
        return false;
      Result.tm_isdst = 1;
    }
    return true;
  }
  // Near the ends of the range, the zone's offset is added field by field.
  if (!ucrtGmtime(Time, Result))
    return false;
  int64_t Local = Result.tm_sec;
  if (isDaylightTime(Zone, Result)) {
    Local -= Zone.Bias + Zone.DstBias;
    Result.tm_isdst = 1;
  } else {
    Local -= Zone.Bias;
  }
  Result.tm_sec = int(Local % 60);
  if (Result.tm_sec < 0) {
    Result.tm_sec += 60;
    Local -= 60;
  }
  Local = Result.tm_min + Local / 60;
  Result.tm_min = int(Local % 60);
  if (Result.tm_min < 0) {
    Result.tm_min += 60;
    Local -= 60;
  }
  Local = Result.tm_hour + Local / 60;
  Result.tm_hour = int(Local % 24);
  if (Result.tm_hour < 0) {
    Result.tm_hour += 24;
    Local -= 24;
  }
  Local /= 24;
  if (Local > 0) {
    Result.tm_wday = (Result.tm_wday + int(Local)) % 7;
    Result.tm_mday += int(Local);
    Result.tm_yday += int(Local);
  } else if (Local < 0) {
    Result.tm_wday = (Result.tm_wday + 7 + int(Local)) % 7;
    Result.tm_mday += int(Local);
    if (Result.tm_mday <= 0) {
      Result.tm_mday += 31;
      Result.tm_yday = Result.tm_yday + int(Local) + 365;
      Result.tm_mon = 11;
      Result.tm_year--;
    } else {
      Result.tm_yday += int(Local);
    }
  }
  return true;
}
} // namespace

std::time_t sys::currentTime() {
  FILETIME Now;
  ::GetSystemTimeAsFileTime(&Now);
  int64_t Ticks = int64_t((uint64_t(Now.dwHighDateTime) << 32) |
                          Now.dwLowDateTime) -
                  116444736000000000LL; // 100 ns units from 1601 to 1970
  int64_t Seconds = Ticks / 10000000;
  return Seconds > MaxTime ? std::time_t(-1) : std::time_t(Seconds);
}

bool sys::utcCalendarTime(std::time_t T, std::tm &Result) {
  return ucrtGmtime(T, Result);
}

bool sys::localCalendarTime(std::time_t T, std::tm &Result) {
  return ucrtLocaltime(T, Result);
}
#else
std::time_t sys::currentTime() { return ::time(nullptr); }

/// gmtime_r as glibc's: any time whose year fits in an int (else false and
/// EOVERFLOW), the zone GMT. The date from the days since 1970 is the
/// proleptic Gregorian calendar's (Howard Hinnant's civil_from_days).
bool sys::utcCalendarTime(std::time_t T, std::tm &Result) {
  constexpr int64_t DaySeconds = 24 * 60 * 60;
  int64_t Days = T / DaySeconds, Rest = T % DaySeconds;
  if (Rest < 0) {
    Rest += DaySeconds;
    --Days;
  }
  // The years of 400 (146,097 days) from 0000-03-01.
  int64_t Shifted = Days + 719468;
  int64_t Era = (Shifted >= 0 ? Shifted : Shifted - 146096) / 146097;
  int64_t DayOfEra = Shifted - Era * 146097;
  int64_t YearOfEra =
      (DayOfEra - DayOfEra / 1460 + DayOfEra / 36524 - DayOfEra / 146096) /
      365;
  int64_t DayOfYear =
      DayOfEra - (365 * YearOfEra + YearOfEra / 4 - YearOfEra / 100);
  int64_t MonthFromMarch = (5 * DayOfYear + 2) / 153;
  int Month = int(MonthFromMarch < 10 ? MonthFromMarch + 2
                                      : MonthFromMarch - 10); // 0-11
  int64_t Year = YearOfEra + Era * 400 + (Month < 2) - 1900;
  if (Year < INT_MIN || Year > INT_MAX) {
    errno = EOVERFLOW;
    return false;
  }
  static constexpr int DaysBefore[] = {0,   31,  59,  90,  120, 151,
                                       181, 212, 243, 273, 304, 334};
  int64_t FullYear = Year + 1900;
  bool Leap =
      FullYear % 4 == 0 && (FullYear % 100 != 0 || FullYear % 400 == 0);
  Result.tm_year = int(Year);
  Result.tm_mon = Month;
  Result.tm_mday = int(DayOfYear - (153 * MonthFromMarch + 2) / 5 + 1);
  Result.tm_yday = DaysBefore[Month] + (Leap && Month > 1) + Result.tm_mday - 1;
  Result.tm_wday = int((Days % 7 + 11) % 7); // 1970-01-01: Thursday
  Result.tm_hour = int(Rest / 3600);
  Result.tm_min = int(Rest / 60 % 60);
  Result.tm_sec = int(Rest % 60);
  Result.tm_isdst = 0;
  Result.tm_gmtoff = 0;
  Result.tm_zone = "GMT";
  return true;
}

bool sys::localCalendarTime(std::time_t T, std::tm &Result) {
  return ::localtime_r(&T, &Result);
}
#endif
