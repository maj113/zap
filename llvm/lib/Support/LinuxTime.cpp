//===- LinuxTime.cpp - gmtime_r and localtime_r without libc --------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// glibc's gmtime_r and localtime_r for Zap's static Linux images. The zone is
// read once, at the first localtime_r, as glibc's tzset does it: TZ unset
// means /etc/localtime, TZ empty means UTC, ":" before a name is dropped; a
// name is a TZif file (absolute, else under TZDIR or /usr/share/zoneinfo),
// else a POSIX rule ("CET-1CEST,M3.5.0,M10.5.0/3"). No name, or no
// /etc/localtime, means UTC; a rule that does not parse, an unnamed zone at
// UTC. A TZif file
// (version 2 or later: its 64-bit data) gives the transitions, the zone of
// the times before the first one (its first standard type), leap second
// corrections, and in its footer the rule for the times after the last one.
// A rule with a daylight zone but no dates takes the transitions of the
// posixrules file, as glibc does; without that file, the US dates
// (M3.2.0,M11.1.0).
//
//===----------------------------------------------------------------------===//

#if defined(__linux__) && defined(__x86_64__)

#include <cerrno>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <unistd.h>

namespace {
constexpr int64_t DaySeconds = 24 * 60 * 60;

bool isLeap(int64_t Year) {
  return Year % 4 == 0 && (Year % 100 != 0 || Year % 400 == 0);
}

constexpr unsigned short DaysBefore[2][13] = {
    {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334, 365},
    {0, 31, 60, 91, 121, 152, 182, 213, 244, 274, 305, 335, 366}};

/// The calendar fields of Time + Offset (UTC when Offset is 0): the
/// proleptic Gregorian calendar (Howard Hinnant's civil_from_days); false and
/// EOVERFLOW when the year does not fit in an int.
bool civilTime(int64_t Time, int64_t Offset, std::tm &Result) {
  int64_t Days = Time / DaySeconds, Rest = Time % DaySeconds + Offset;
  while (Rest < 0) {
    Rest += DaySeconds;
    --Days;
  }
  while (Rest >= DaySeconds) {
    Rest -= DaySeconds;
    ++Days;
  }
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
  int64_t Year = YearOfEra + Era * 400 + (Month < 2);
  if (Year - 1900 < INT_MIN || Year - 1900 > INT_MAX) {
    errno = EOVERFLOW;
    return false;
  }
  Result.tm_year = int(Year - 1900);
  Result.tm_mon = Month;
  Result.tm_mday = int(DayOfYear - (153 * MonthFromMarch + 2) / 5 + 1);
  Result.tm_yday = DaysBefore[isLeap(Year)][Month] + Result.tm_mday - 1;
  Result.tm_wday = int((Days % 7 + 11) % 7); // 1970-01-01: Thursday
  Result.tm_hour = int(Rest / 3600);
  Result.tm_min = int(Rest / 60 % 60);
  Result.tm_sec = int(Rest % 60);
  return true;
}

// A POSIX TZ rule: the standard zone, and optionally the daylight one with
// the dates its time starts and ends.
struct ChangeRule {
  enum : char { DayOfYear, JulianNoLeap, MonthWeekDay } Kind; // glibc's J0, J1, M
  int Day, Week, Month;
  int Seconds; // the local time of the change
};
struct Rule {
  char Names[2][32];
  int Offsets[2]; // seconds east of UTC
  bool HasDaylight;
  bool Unruled; // a daylight zone without dates: posixrules gives them
  ChangeRule Changes[2]; // the start and the end of daylight time
};

// A TZif file's zone types and transitions.
struct ZoneType {
  int Offset;
  bool Daylight;
  unsigned char NameIndex;
  bool Standard, Universal; // transitions to it are in standard time, in UTC
};
struct LeapSecond {
  int64_t Time;
  int64_t Correction;
};

struct Zone {
  bool FromFile;
  Rule Posix;
  bool HasFooter;
  Rule Footer;
  int64_t *Transitions;
  unsigned char *TransitionTypes;
  size_t TransitionCount;
  ZoneType *Types;
  size_t TypeCount;
  char *Names;
  size_t NamesSize;
  LeapSecond *Leaps;
  size_t LeapCount;
} TheZone;

// Parsing of a POSIX rule, as lenient as glibc's __tzset_parse_tz: what
// parses before an error stays (a standard name without an offset is that
// name at UTC), out-of-range parts of an offset are clamped.

bool isAlpha(char C) { return (C >= 'a' && C <= 'z') || (C >= 'A' && C <= 'Z'); }
bool isDigit(char C) { return C >= '0' && C <= '9'; }

/// A name of at least three letters, or <...> of letters, digits, + and -.
bool parseName(const char *&P, char (&Name)[32]) {
  const char *Start = P, *Q = P;
  while (isAlpha(*Q))
    ++Q;
  size_t Length = size_t(Q - Start);
  if (Length < 3) {
    Q = P;
    if (*Q++ != '<')
      return false;
    Start = Q;
    while (isAlpha(*Q) || isDigit(*Q) || *Q == '+' || *Q == '-')
      ++Q;
    Length = size_t(Q - Start);
    if (*Q++ != '>' || Length < 3)
      return false;
  }
  if (Length >= sizeof Name)
    Length = sizeof Name - 1;
  memcpy(Name, Start, Length);
  Name[Length] = '\0';
  P = Q;
  return true;
}

/// Up to three numbers separated by colons (sscanf's "%hu%n:%hu%n:%hu%n");
/// false if there is no first one.
bool parseClock(const char *&P, unsigned Parts[3]) {
  if (!isDigit(*P))
    return false;
  const char *Q = P;
  for (int I = 0; I < 3; ++I) {
    if (I) {
      if (*Q != ':' || !isDigit(Q[1]))
        break;
      ++Q;
    }
    unsigned Value = 0;
    while (isDigit(*Q))
      Value = (Value * 10 + unsigned(*Q++ - '0')) & 0xffff;
    Parts[I] = Value;
    P = Q;
  }
  return true;
}

/// glibc's parse_offset: [+-]hh[:mm[:ss]] west of UTC, stored east; the
/// daylight zone defaults to an hour east of the standard one.
bool parseOffset(const char *&P, Rule &R, int Which) {
  if (Which == 0 && *P != '+' && *P != '-' && !isDigit(*P))
    return false;
  int Sign = -1;
  if (*P == '+' || *P == '-')
    Sign = *P++ == '-' ? 1 : -1;
  unsigned Parts[3] = {0, 0, 0};
  if (parseClock(P, Parts)) {
    unsigned Hours = Parts[0] > 24 ? 24 : Parts[0];
    unsigned Minutes = Parts[1] > 59 ? 59 : Parts[1];
    unsigned Seconds = Parts[2] > 59 ? 59 : Parts[2];
    R.Offsets[Which] = Sign * int(Hours * 3600 + Minutes * 60 + Seconds);
  } else if (Which == 0) {
    R.Offsets[0] = 0;
    return false;
  } else {
    R.Offsets[1] = R.Offsets[0] + 3600;
  }
  return true;
}

const char *parseUnsigned(const char *P, unsigned long &Value) {
  if (!isDigit(*P))
    return nullptr;
  Value = 0;
  for (; isDigit(*P); ++P)
    if (Value < 100000)
      Value = Value * 10 + unsigned(*P - '0');
  return P;
}

/// glibc's parse_rule: [,]Jn, n or Mm.w.d (nothing: the US dates), then
/// [/[+-]hh[:mm[:ss]]] (2:00 by default).
bool parseChange(const char *&P, ChangeRule &Change, int Which) {
  const char *Q = P + (*P == ',');
  if (*Q == 'J' || isDigit(*Q)) {
    Change.Kind = *Q == 'J' ? ChangeRule::JulianNoLeap : ChangeRule::DayOfYear;
    if (*Q == 'J' && !isDigit(*++Q))
      return false;
    unsigned long Day;
    Q = parseUnsigned(Q, Day);
    if (!Q || Day > 365 || (Change.Kind == ChangeRule::JulianNoLeap && !Day))
      return false;
    Change.Day = int(Day);
  } else if (*Q == 'M') {
    unsigned long Month, Week, Day;
    if (!(Q = parseUnsigned(Q + 1, Month)) || *Q != '.' ||
        !(Q = parseUnsigned(Q + 1, Week)) || *Q != '.' ||
        !(Q = parseUnsigned(Q + 1, Day)) || Month < 1 || Month > 12 ||
        Week < 1 || Week > 5 || Day > 6)
      return false;
    Change = {ChangeRule::MonthWeekDay, int(Day), int(Week), int(Month), 0};
  } else if (!*Q) {
    Change = {ChangeRule::MonthWeekDay, 0, Which ? 1 : 2, Which ? 11 : 3, 0};
  } else {
    return false;
  }
  if (*Q && *Q != '/' && *Q != ',')
    return false;
  Change.Seconds = 2 * 3600;
  if (*Q == '/') {
    if (!*++Q)
      return false;
    bool Negative = *Q == '-';
    Q += Negative;
    unsigned Parts[3] = {2, 0, 0};
    parseClock(Q, Parts);
    int Seconds = int(Parts[0] * 3600 + Parts[1] * 60 + Parts[2]);
    Change.Seconds = Negative ? -Seconds : Seconds;
  }
  P = Q;
  return true;
}

/// Parses \p Text into \p R as glibc does, which accepts any text: the
/// unparsed rest is ignored. False only if not even a standard name parses.
bool parseRule(const char *P, Rule &R) {
  R = {};
  if (!parseName(P, R.Names[0]))
    return false;
  if (!parseOffset(P, R, 0))
    return true;
  if (!*P) {
    memcpy(R.Names[1], R.Names[0], sizeof R.Names[1]);
    R.Offsets[1] = R.Offsets[0];
    return true;
  }
  R.HasDaylight = true;
  if (parseName(P, R.Names[1])) {
    parseOffset(P, R, 1);
    R.Unruled = !*P || (P[0] == ',' && !P[1]);
  }
  if (parseChange(P, R.Changes[0], 0))
    parseChange(P, R.Changes[1], 1);
  return true;
}

/// glibc's compute_change: the UTC time of the change in Year, whose local
/// time is in the zone with Offset.
int64_t changeTime(const ChangeRule &Change, int64_t Year, int Offset) {
  int64_t Time = 0;
  if (Year > 1970)
    Time = ((Year - 1970) * 365 + ((Year - 1) / 4 - 1970 / 4) -
            ((Year - 1) / 100 - 1970 / 100) +
            ((Year - 1) / 400 - 1970 / 400)) *
           DaySeconds;
  switch (Change.Kind) {
  case ChangeRule::JulianNoLeap:
    Time += (Change.Day - 1) * DaySeconds;
    if (Change.Day >= 60 && isLeap(Year))
      Time += DaySeconds;
    break;
  case ChangeRule::DayOfYear:
    Time += Change.Day * DaySeconds;
    break;
  case ChangeRule::MonthWeekDay: {
    const unsigned short *Before = DaysBefore[isLeap(Year)];
    Time += Before[Change.Month - 1] * DaySeconds;
    // Zeller's congruence: the day of the week of the month's first day.
    int M1 = (Change.Month + 9) % 12 + 1;
    int64_t Y0 = Change.Month <= 2 ? Year - 1 : Year;
    int64_t Y1 = Y0 / 100, Y2 = Y0 % 100;
    int64_t Weekday =
        ((26 * M1 - 2) / 10 + 1 + Y2 + Y2 / 4 + Y1 / 4 - 2 * Y1) % 7;
    if (Weekday < 0)
      Weekday += 7;
    int64_t Day = Change.Day - Weekday;
    if (Day < 0)
      Day += 7;
    for (int I = 1; I < Change.Week; ++I) {
      if (Day + 7 >= Before[Change.Month] - Before[Change.Month - 1])
        break;
      Day += 7;
    }
    Time += Day * DaySeconds;
    break;
  }
  }
  return Time - Offset + Change.Seconds;
}

/// The zone (0 standard, 1 daylight) of the rule at Time.
int ruleZone(const Rule &R, int64_t Time) {
  if (!R.HasDaylight)
    return 0;
  std::tm Utc;
  if (!civilTime(Time, 0, Utc))
    return 0;
  int64_t Year = int64_t(Utc.tm_year) + 1900;
  int64_t Start = changeTime(R.Changes[0], Year, R.Offsets[0]);
  int64_t End = changeTime(R.Changes[1], Year, R.Offsets[1]);
  bool Daylight = Start > End ? (Time < End || Time >= Start)
                              : (Time >= Start && Time < End);
  return Daylight ? 1 : 0;
}

// Reading a TZif file.

bool readFile(const char *Path, char *&Data, size_t &Size) {
  int Fd = open(Path, O_RDONLY | O_CLOEXEC);
  if (Fd < 0)
    return false;
  size_t Capacity = 65536;
  Data = static_cast<char *>(malloc(Capacity));
  Size = 0;
  for (;;) {
    if (Size == Capacity) {
      if (Capacity >= (1 << 24))
        break;
      Capacity *= 2;
      Data = static_cast<char *>(realloc(Data, Capacity));
    }
    ssize_t Got = read(Fd, Data + Size, Capacity - Size);
    if (Got <= 0)
      break;
    Size += size_t(Got);
  }
  close(Fd);
  return true;
}

int64_t bigEndian(const unsigned char *P, int Bytes) {
  uint64_t Value = 0;
  for (int I = 0; I < Bytes; ++I)
    Value = Value << 8 | P[I];
  if (Bytes == 4)
    return int32_t(uint32_t(Value));
  return int64_t(Value);
}

/// Reads a TZif file into Z; false if it is none.
bool readZoneFile(const char *Path, Zone &Z) {
  char *Data;
  size_t Size;
  if (!readFile(Path, Data, Size))
    return false;
  auto *P = reinterpret_cast<const unsigned char *>(Data);
  const unsigned char *End = P + Size;
  auto counts = [&](const unsigned char *Header, size_t (&C)[6]) {
    for (int I = 0; I < 6; ++I)
      C[I] = size_t(bigEndian(Header + 20 + 4 * I, 4));
  };
  if (Size < 44 || memcmp(P, "TZif", 4)) {
    free(Data);
    return false;
  }
  // isutcnt, isstdcnt, leapcnt, timecnt, typecnt, charcnt
  size_t C[6];
  counts(P, C);
  int TimeBytes = 4;
  if (P[4] >= '2') {
    // Skip the version 1 data to the 64-bit header.
    P += 44 + C[3] * 4 + C[3] + C[4] * 6 + C[5] + C[2] * 8 + C[1] + C[0];
    if (P + 44 > End || memcmp(P, "TZif", 4)) {
      free(Data);
      return false;
    }
    counts(P, C);
    TimeBytes = 8;
  }
  const unsigned char *Q = P + 44;
  size_t Needed = C[3] * TimeBytes + C[3] + C[4] * 6 + C[5] +
                  C[2] * (TimeBytes + 4) + C[1] + C[0];
  if (Q + Needed > End || C[4] == 0) {
    free(Data);
    return false;
  }
  Z.TransitionCount = C[3];
  Z.Transitions = static_cast<int64_t *>(malloc((C[3] + 1) * 8));
  Z.TransitionTypes = static_cast<unsigned char *>(malloc(C[3] + 1));
  for (size_t I = 0; I < C[3]; ++I, Q += TimeBytes)
    Z.Transitions[I] = bigEndian(Q, TimeBytes);
  for (size_t I = 0; I < C[3]; ++I)
    Z.TransitionTypes[I] = *Q++ < C[4] ? Q[-1] : 0;
  Z.TypeCount = C[4];
  Z.Types = static_cast<ZoneType *>(malloc(C[4] * sizeof(ZoneType)));
  for (size_t I = 0; I < C[4]; ++I, Q += 6)
    Z.Types[I] = {int(bigEndian(Q, 4)), Q[4] != 0,
                  Q[5] < C[5] ? Q[5] : (unsigned char)0, false, false};
  Z.NamesSize = C[5];
  Z.Names = static_cast<char *>(malloc(C[5] + 1));
  memcpy(Z.Names, Q, C[5]);
  Z.Names[C[5]] = '\0';
  Q += C[5];
  Z.LeapCount = C[2];
  Z.Leaps = static_cast<LeapSecond *>(malloc((C[2] + 1) * sizeof(LeapSecond)));
  for (size_t I = 0; I < C[2]; ++I, Q += TimeBytes + 4)
    Z.Leaps[I] = {bigEndian(Q, TimeBytes), bigEndian(Q + TimeBytes, 4)};
  for (size_t I = 0; I < C[1]; ++I, ++Q)
    if (I < C[4])
      Z.Types[I].Standard = *Q != 0;
  for (size_t I = 0; I < C[0]; ++I, ++Q)
    if (I < C[4])
      Z.Types[I].Universal = *Q != 0;
  // The footer: "\n" rule "\n".
  if (TimeBytes == 8 && Q < End && *Q == '\n') {
    const unsigned char *Start = ++Q;
    while (Q < End && *Q != '\n')
      ++Q;
    char Text[64];
    size_t Length = size_t(Q - Start);
    if (Q < End && Length && Length < sizeof Text) {
      memcpy(Text, Start, Length);
      Text[Length] = '\0';
      Z.HasFooter = parseRule(Text, Z.Footer);
    }
  }
  free(Data);
  Z.FromFile = true;
  return true;
}

/// The file of zone \p Name: itself if absolute, else in TZDIR or
/// /usr/share/zoneinfo.
const char *zoneFile(const char *Name, char (&Path)[4096]) {
  if (*Name == '/')
    return Name;
  const char *Directory = getenv("TZDIR");
  if (!Directory || !*Directory)
    Directory = "/usr/share/zoneinfo";
  size_t D = strlen(Directory), N = strlen(Name);
  if (D + 1 + N >= sizeof Path)
    return Name;
  memcpy(Path, Directory, D);
  Path[D] = '/';
  memcpy(Path + D + 1, Name, N + 1);
  return Path;
}

/// glibc's __tzfile_default: a daylight rule without dates takes the
/// transitions of the posixrules file, shifted to the rule's offsets, with
/// the rule's names. The shifts keep glibc 2.39's arithmetic as it is,
/// including the daylight offset it leaves at 0 for a file with transitions.
void loadDefaultRules(Zone &Z) {
  Zone D = {};
  char Path[4096];
  if (!readZoneFile(zoneFile("posixrules", Path), D) || D.TypeCount < 2)
    return;
  const Rule &User = Z.Posix;
  int RuleStandard = 0, RuleDaylight = 0;
  if (!D.TransitionCount)
    RuleStandard = RuleDaylight = D.Types[0].Offset;
  for (size_t I = D.TransitionCount; I-- > 0;)
    if (!D.Types[D.TransitionTypes[I]].Daylight) {
      RuleStandard = D.Types[D.TransitionTypes[I]].Offset;
      break;
    }
  bool PreviousDaylight = false;
  for (size_t I = 0; I < D.TransitionCount; ++I) {
    const ZoneType &T = D.Types[D.TransitionTypes[I]];
    if (!T.Universal)
      D.Transitions[I] += PreviousDaylight && !T.Standard
                              ? User.Offsets[1] - RuleDaylight
                              : User.Offsets[0] - RuleStandard;
    PreviousDaylight = T.Daylight;
    D.TransitionTypes[I] = T.Daylight;
  }
  size_t StandardLength = strlen(User.Names[0]) + 1;
  size_t DaylightLength = strlen(User.Names[1]) + 1;
  free(D.Names);
  D.Names = static_cast<char *>(malloc(StandardLength + DaylightLength));
  memcpy(D.Names, User.Names[0], StandardLength);
  memcpy(D.Names + StandardLength, User.Names[1], DaylightLength);
  D.NamesSize = StandardLength + DaylightLength;
  D.TypeCount = 2;
  D.Types[0] = {User.Offsets[0], false, 0, false, false};
  D.Types[1] = {User.Offsets[1], true, (unsigned char)StandardLength, false,
                false};
  // After the last transition the footer applies as it is, with its own
  // offsets and names: glibc 2.39 means to put the rule's names there, but
  // its test for a posixrules zone never holds.
  Z = D;
}

void loadZone() {
  Zone &Z = TheZone;
  const char *Tz = getenv("TZ");
  if (!Tz)
    Tz = "/etc/localtime";
  else if (!*Tz)
    Tz = "Universal";
  if (*Tz == ':')
    ++Tz;
  char Path[4096];
  if (*Tz && readZoneFile(zoneFile(Tz, Path), Z))
    return;
  // No file: UTC if the TZ names none or the default, else the rule.
  if (!*Tz || !strcmp(Tz, "/etc/localtime")) {
    memcpy(Z.Posix.Names[0], "UTC", 4);
    memcpy(Z.Posix.Names[1], "UTC", 4);
    return;
  }
  parseRule(Tz, Z.Posix);
  if (Z.Posix.Unruled)
    loadDefaultRules(Z);
}

/// glibc's choice of type for times before the first transition: the first
/// standard one, else the first.
size_t firstStandardType(const Zone &Z) {
  for (size_t I = 0; I < Z.TypeCount; ++I)
    if (!Z.Types[I].Daylight)
      return I;
  return 0;
}

/// The offset, daylight flag and name of the zone at Time; the leap second
/// correction to subtract and whether Time is a leap second.
void zoneAt(int64_t Time, int &Offset, bool &Daylight, const char *&Name,
            int64_t &LeapCorrection, int &LeapHit) {
  const Zone &Z = TheZone;
  LeapCorrection = 0;
  LeapHit = 0;
  const Rule *R = &Z.Posix;
  if (Z.FromFile) {
    if (Z.TransitionCount &&
        Time >= Z.Transitions[Z.TransitionCount - 1] && Z.HasFooter) {
      R = &Z.Footer;
    } else {
      size_t Type;
      if (!Z.TransitionCount || Time < Z.Transitions[0]) {
        Type = firstStandardType(Z);
      } else {
        size_t Low = 0, High = Z.TransitionCount; // Transitions[Low] <= Time
        while (High - Low > 1) {
          size_t Middle = (Low + High) / 2;
          if (Time < Z.Transitions[Middle])
            High = Middle;
          else
            Low = Middle;
        }
        Type = Z.TransitionTypes[Low];
      }
      const ZoneType &T = Z.Types[Type];
      Offset = T.Offset;
      Daylight = T.Daylight;
      Name = Z.Names + T.NameIndex;
      // Leap seconds: the last correction at or before Time; a hit when
      // Time is the inserted second.
      for (size_t I = Z.LeapCount; I-- > 0;) {
        if (Time < Z.Leaps[I].Time)
          continue;
        LeapCorrection = Z.Leaps[I].Correction;
        if (Time == Z.Leaps[I].Time &&
            ((I == 0 && Z.Leaps[I].Correction > 0) ||
             (I > 0 && Z.Leaps[I].Correction > Z.Leaps[I - 1].Correction))) {
          LeapHit = 1;
          for (; I > 0 && Z.Leaps[I].Time == Z.Leaps[I - 1].Time + 1 &&
                 Z.Leaps[I].Correction == Z.Leaps[I - 1].Correction + 1;
               --I)
            ++LeapHit;
        }
        break;
      }
      return;
    }
  }
  int Which = ruleZone(*R, Time);
  Offset = R->Offsets[Which];
  Daylight = Which == 1;
  Name = R->Names[Which];
}

int ZoneLoaded;
} // namespace

extern "C" {

std::tm *gmtime_r(const time_t *Time, std::tm *Result) noexcept {
  if (!civilTime(*Time, 0, *Result))
    return nullptr;
  Result->tm_isdst = 0;
  Result->tm_gmtoff = 0;
  Result->tm_zone = "GMT";
  return Result;
}

std::tm *localtime_r(const time_t *Time, std::tm *Result) noexcept {
  // The zone is read once; threads that race here read it once each and
  // agree.
  if (!__atomic_load_n(&ZoneLoaded, __ATOMIC_ACQUIRE)) {
    static volatile int Lock;
    while (__atomic_exchange_n(&Lock, 1, __ATOMIC_ACQUIRE))
      ;
    if (!ZoneLoaded) {
      loadZone();
      __atomic_store_n(&ZoneLoaded, 1, __ATOMIC_RELEASE);
    }
    __atomic_store_n(&Lock, 0, __ATOMIC_RELEASE);
  }
  int Offset;
  bool Daylight;
  const char *Name;
  int64_t LeapCorrection;
  int LeapHit;
  zoneAt(*Time, Offset, Daylight, Name, LeapCorrection, LeapHit);
  if (!civilTime(*Time, Offset - LeapCorrection, *Result))
    return nullptr;
  Result->tm_sec += LeapHit;
  Result->tm_isdst = Daylight;
  Result->tm_gmtoff = Offset;
  Result->tm_zone = Name;
  return Result;
}

} // extern "C"

#endif
