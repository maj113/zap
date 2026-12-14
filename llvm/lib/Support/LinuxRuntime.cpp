//===- LinuxRuntime.cpp - The C++ runtime of Zap's Linux images -----------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// What libstdc++ and libsupc++ give a program out of line, for Zap's programs
// on Linux, which link no C++ library (Unix/Entry.inc): the std::string
// members the headers declare as extern templates, the red-black tree and list
// node algorithms (the HP/SGI STL's), std::hash's byte hash and the unordered
// containers' bucket policy (both libstdc++'s, with its primes, so that hashes,
// bucket counts and iteration orders stay libstdc++'s: the TableGen programs'
// output depends on some), system_error's categories, std::thread and
// std::condition_variable on pthreads, the clocks, the exception helpers
// (which end the program as an uncaught exception does: Zap has none), and
// the C++ ABI's static guards, pure virtual call and thread_local destructors.
// Written for libstdc++ 13's headers.
//
//===----------------------------------------------------------------------===//

#define _GLIBCXX_THREAD_IMPL 1
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <list>
#include <map>
#include <memory>
#include <new>
#include <pthread.h>
#include <stdexcept>
#include <string>
#include <sys/sysinfo.h>
#include <system_error>
#include <thread>
#include <typeinfo>
#include <unistd.h>
#include <unordered_map>

extern "C" int __cxa_thread_atexit_impl(void (*)(void *), void *, void *);

namespace {
void writeError(const char *Text) {
  for (size_t Size = strlen(Text); Size;) {
    ssize_t Written = ::write(2, Text, Size);
    if (Written <= 0)
      return;
    Text += Written;
    Size -= size_t(Written);
  }
}

/// Ends the program as libstdc++'s verbose terminate handler does for an
/// exception nobody catches.
[[noreturn]] void uncaught(const char *Type, const char *What) {
  writeError("terminate called after throwing an instance of '");
  writeError(Type);
  writeError("'\n  what():  ");
  writeError(What);
  writeError("\n");
  abort();
}
} // namespace

// The members of std::string, which <string> declares extern.
template class std::__cxx11::basic_string<char>;

namespace std {

void terminate() noexcept {
  writeError("terminate called without an active exception\n");
  abort();
}

const nothrow_t nothrow{};

/// std::hash of strings: libstdc++'s 64-bit Murmur hash (MurmurHash64A's
/// rounds; the tail read little-endian as one word).
size_t _Hash_bytes(const void *Data, size_t Length, size_t Seed) {
  const size_t Mul = (size_t(0xc6a4a793) << 32) + 0x5bd1e995;
  auto ShiftMix = [](size_t V) { return V ^ (V >> 47); };
  const unsigned char *Bytes = static_cast<const unsigned char *>(Data);
  const unsigned char *End = Bytes + (Length & ~size_t(7));
  size_t Hash = Seed ^ (Length * Mul);
  for (; Bytes != End; Bytes += 8) {
    size_t Word;
    memcpy(&Word, Bytes, sizeof(Word));
    Hash = (Hash ^ ShiftMix(Word * Mul) * Mul) * Mul;
  }
  if (size_t Tail = Length & 7) {
    size_t Word = 0;
    while (Tail)
      Word = (Word << 8) + End[--Tail];
    Hash = (Hash ^ Word) * Mul;
  }
  return ShiftMix(ShiftMix(Hash) * Mul);
}

void __throw_bad_alloc() { uncaught("std::bad_alloc", "std::bad_alloc"); }
void __throw_bad_array_new_length() {
  uncaught("std::bad_array_new_length", "std::bad_array_new_length");
}
void __throw_bad_function_call() {
  uncaught("std::bad_function_call", "bad_function_call");
}
void __throw_logic_error(const char *What) {
  uncaught("std::logic_error", What);
}
void __throw_length_error(const char *What) {
  uncaught("std::length_error", What);
}
void __throw_out_of_range(const char *What) {
  uncaught("std::out_of_range", What);
}
void __throw_system_error(int Error) {
  uncaught("std::system_error", generic_category().message(Error).c_str());
}

/// The formats libstdc++'s __throw_out_of_range_fmt understands: %s, %zu
/// and %%.
void __throw_out_of_range_fmt(const char *Format, ...) {
  char Message[512];
  size_t Size = 0;
  auto Put = [&](char C) {
    if (Size + 1 < sizeof(Message))
      Message[Size++] = C;
  };
  va_list Arguments;
  va_start(Arguments, Format);
  for (const char *P = Format; *P; ++P) {
    if (*P != '%') {
      Put(*P);
    } else if (P[1] == 's') {
      for (const char *S = va_arg(Arguments, const char *); *S; ++S)
        Put(*S);
      ++P;
    } else if (P[1] == 'z' && P[2] == 'u') {
      char Digits[24];
      int Count = 0;
      size_t Value = va_arg(Arguments, size_t);
      do
        Digits[Count++] = char('0' + Value % 10);
      while (Value /= 10);
      while (Count)
        Put(Digits[--Count]);
      P += 2;
    } else if (P[1] == '%') {
      Put('%');
      ++P;
    } else {
      Put(*P);
    }
  }
  va_end(Arguments);
  Message[Size] = '\0';
  uncaught("std::out_of_range", Message);
}

// The red-black tree of std::map and std::set: the HP/SGI STL's algorithms.
// The header node is red; its parent is the root, its left the leftmost
// node and its right the rightmost.
static void rotateLeft(_Rb_tree_node_base *X, _Rb_tree_node_base *&Root) {
  _Rb_tree_node_base *Y = X->_M_right;
  X->_M_right = Y->_M_left;
  if (Y->_M_left)
    Y->_M_left->_M_parent = X;
  Y->_M_parent = X->_M_parent;
  if (X == Root)
    Root = Y;
  else if (X == X->_M_parent->_M_left)
    X->_M_parent->_M_left = Y;
  else
    X->_M_parent->_M_right = Y;
  Y->_M_left = X;
  X->_M_parent = Y;
}

static void rotateRight(_Rb_tree_node_base *X, _Rb_tree_node_base *&Root) {
  _Rb_tree_node_base *Y = X->_M_left;
  X->_M_left = Y->_M_right;
  if (Y->_M_right)
    Y->_M_right->_M_parent = X;
  Y->_M_parent = X->_M_parent;
  if (X == Root)
    Root = Y;
  else if (X == X->_M_parent->_M_right)
    X->_M_parent->_M_right = Y;
  else
    X->_M_parent->_M_left = Y;
  Y->_M_right = X;
  X->_M_parent = Y;
}

_Rb_tree_node_base *_Rb_tree_increment(_Rb_tree_node_base *X) throw() {
  if (X->_M_right) {
    X = X->_M_right;
    while (X->_M_left)
      X = X->_M_left;
    return X;
  }
  _Rb_tree_node_base *Y = X->_M_parent;
  while (X == Y->_M_right) {
    X = Y;
    Y = Y->_M_parent;
  }
  // From the rightmost node of a tree of one node, Y is the header, whose
  // right is X: X stays the header.
  if (X->_M_right != Y)
    X = Y;
  return X;
}

const _Rb_tree_node_base *
_Rb_tree_increment(const _Rb_tree_node_base *X) throw() {
  return _Rb_tree_increment(const_cast<_Rb_tree_node_base *>(X));
}

_Rb_tree_node_base *_Rb_tree_decrement(_Rb_tree_node_base *X) throw() {
  // The header (end()) goes to the rightmost node.
  if (X->_M_color == _S_red && X->_M_parent->_M_parent == X)
    return X->_M_right;
  if (X->_M_left) {
    X = X->_M_left;
    while (X->_M_right)
      X = X->_M_right;
    return X;
  }
  _Rb_tree_node_base *Y = X->_M_parent;
  while (X == Y->_M_left) {
    X = Y;
    Y = Y->_M_parent;
  }
  return Y;
}

const _Rb_tree_node_base *
_Rb_tree_decrement(const _Rb_tree_node_base *X) throw() {
  return _Rb_tree_decrement(const_cast<_Rb_tree_node_base *>(X));
}

void _Rb_tree_insert_and_rebalance(const bool InsertLeft,
                                   _Rb_tree_node_base *X,
                                   _Rb_tree_node_base *P,
                                   _Rb_tree_node_base &Header) throw() {
  _Rb_tree_node_base *&Root = Header._M_parent;
  X->_M_parent = P;
  X->_M_left = nullptr;
  X->_M_right = nullptr;
  X->_M_color = _S_red;
  if (InsertLeft) {
    P->_M_left = X; // Also the leftmost when P is the header.
    if (P == &Header) {
      Header._M_parent = X;
      Header._M_right = X;
    } else if (P == Header._M_left) {
      Header._M_left = X;
    }
  } else {
    P->_M_right = X;
    if (P == Header._M_right)
      Header._M_right = X;
  }
  while (X != Root && X->_M_parent->_M_color == _S_red) {
    _Rb_tree_node_base *Grandparent = X->_M_parent->_M_parent;
    if (X->_M_parent == Grandparent->_M_left) {
      _Rb_tree_node_base *Uncle = Grandparent->_M_right;
      if (Uncle && Uncle->_M_color == _S_red) {
        X->_M_parent->_M_color = _S_black;
        Uncle->_M_color = _S_black;
        Grandparent->_M_color = _S_red;
        X = Grandparent;
      } else {
        if (X == X->_M_parent->_M_right) {
          X = X->_M_parent;
          rotateLeft(X, Root);
        }
        X->_M_parent->_M_color = _S_black;
        Grandparent->_M_color = _S_red;
        rotateRight(Grandparent, Root);
      }
    } else {
      _Rb_tree_node_base *Uncle = Grandparent->_M_left;
      if (Uncle && Uncle->_M_color == _S_red) {
        X->_M_parent->_M_color = _S_black;
        Uncle->_M_color = _S_black;
        Grandparent->_M_color = _S_red;
        X = Grandparent;
      } else {
        if (X == X->_M_parent->_M_left) {
          X = X->_M_parent;
          rotateRight(X, Root);
        }
        X->_M_parent->_M_color = _S_black;
        Grandparent->_M_color = _S_red;
        rotateLeft(Grandparent, Root);
      }
    }
  }
  Root->_M_color = _S_black;
}

_Rb_tree_node_base *
_Rb_tree_rebalance_for_erase(_Rb_tree_node_base *const Z,
                             _Rb_tree_node_base &Header) throw() {
  _Rb_tree_node_base *&Root = Header._M_parent;
  _Rb_tree_node_base *&Leftmost = Header._M_left;
  _Rb_tree_node_base *&Rightmost = Header._M_right;
  _Rb_tree_node_base *Y = Z;
  _Rb_tree_node_base *X = nullptr;
  _Rb_tree_node_base *XParent = nullptr;

  if (!Y->_M_left) {
    X = Y->_M_right; // Z has at most one child: X, which may be null.
  } else if (!Y->_M_right) {
    X = Y->_M_left; // Z has exactly one child: X.
  } else {
    // Z has two children: Y becomes its successor, X Y's right child.
    Y = Y->_M_right;
    while (Y->_M_left)
      Y = Y->_M_left;
    X = Y->_M_right;
  }
  if (Y != Z) {
    // Y takes Z's place.
    Z->_M_left->_M_parent = Y;
    Y->_M_left = Z->_M_left;
    if (Y != Z->_M_right) {
      XParent = Y->_M_parent;
      if (X)
        X->_M_parent = Y->_M_parent;
      Y->_M_parent->_M_left = X;
      Y->_M_right = Z->_M_right;
      Z->_M_right->_M_parent = Y;
    } else {
      XParent = Y;
    }
    if (Root == Z)
      Root = Y;
    else if (Z->_M_parent->_M_left == Z)
      Z->_M_parent->_M_left = Y;
    else
      Z->_M_parent->_M_right = Y;
    Y->_M_parent = Z->_M_parent;
    _Rb_tree_color Color = Y->_M_color;
    Y->_M_color = Z->_M_color;
    Z->_M_color = Color;
    Y = Z; // Y is the node actually removed.
  } else {
    XParent = Y->_M_parent;
    if (X)
      X->_M_parent = Y->_M_parent;
    if (Root == Z)
      Root = X;
    else if (Z->_M_parent->_M_left == Z)
      Z->_M_parent->_M_left = X;
    else
      Z->_M_parent->_M_right = X;
    if (Leftmost == Z)
      Leftmost = Z->_M_right ? _Rb_tree_node_base::_S_minimum(X) : Z->_M_parent;
    if (Rightmost == Z)
      Rightmost = Z->_M_left ? _Rb_tree_node_base::_S_maximum(X) : Z->_M_parent;
  }
  if (Y->_M_color != _S_red) {
    while (X != Root && (!X || X->_M_color == _S_black)) {
      if (X == XParent->_M_left) {
        _Rb_tree_node_base *W = XParent->_M_right;
        if (W->_M_color == _S_red) {
          W->_M_color = _S_black;
          XParent->_M_color = _S_red;
          rotateLeft(XParent, Root);
          W = XParent->_M_right;
        }
        if ((!W->_M_left || W->_M_left->_M_color == _S_black) &&
            (!W->_M_right || W->_M_right->_M_color == _S_black)) {
          W->_M_color = _S_red;
          X = XParent;
          XParent = XParent->_M_parent;
        } else {
          if (!W->_M_right || W->_M_right->_M_color == _S_black) {
            W->_M_left->_M_color = _S_black;
            W->_M_color = _S_red;
            rotateRight(W, Root);
            W = XParent->_M_right;
          }
          W->_M_color = XParent->_M_color;
          XParent->_M_color = _S_black;
          if (W->_M_right)
            W->_M_right->_M_color = _S_black;
          rotateLeft(XParent, Root);
          break;
        }
      } else {
        _Rb_tree_node_base *W = XParent->_M_left;
        if (W->_M_color == _S_red) {
          W->_M_color = _S_black;
          XParent->_M_color = _S_red;
          rotateRight(XParent, Root);
          W = XParent->_M_left;
        }
        if ((!W->_M_right || W->_M_right->_M_color == _S_black) &&
            (!W->_M_left || W->_M_left->_M_color == _S_black)) {
          W->_M_color = _S_red;
          X = XParent;
          XParent = XParent->_M_parent;
        } else {
          if (!W->_M_left || W->_M_left->_M_color == _S_black) {
            W->_M_right->_M_color = _S_black;
            W->_M_color = _S_red;
            rotateLeft(W, Root);
            W = XParent->_M_left;
          }
          W->_M_color = XParent->_M_color;
          XParent->_M_color = _S_black;
          if (W->_M_left)
            W->_M_left->_M_color = _S_black;
          rotateRight(XParent, Root);
          break;
        }
      }
    }
    if (X)
      X->_M_color = _S_black;
  }
  return Y;
}

namespace __detail {

// The node links of std::list, circular through the list's own node.
void _List_node_base::swap(_List_node_base &X, _List_node_base &Y) noexcept {
  if (X._M_next != &X) {
    if (Y._M_next != &Y) {
      std::swap(X._M_next, Y._M_next);
      std::swap(X._M_prev, Y._M_prev);
      X._M_next->_M_prev = X._M_prev->_M_next = &X;
      Y._M_next->_M_prev = Y._M_prev->_M_next = &Y;
    } else {
      Y._M_next = X._M_next;
      Y._M_prev = X._M_prev;
      Y._M_next->_M_prev = Y._M_prev->_M_next = &Y;
      X._M_next = X._M_prev = &X;
    }
  } else if (Y._M_next != &Y) {
    X._M_next = Y._M_next;
    X._M_prev = Y._M_prev;
    X._M_next->_M_prev = X._M_prev->_M_next = &X;
    Y._M_next = Y._M_prev = &Y;
  }
}

void _List_node_base::_M_transfer(_List_node_base *const First,
                                  _List_node_base *const Last) noexcept {
  // Moves [First, Last) before this node.
  if (this == Last)
    return;
  Last->_M_prev->_M_next = this;
  First->_M_prev->_M_next = Last;
  this->_M_prev->_M_next = First;
  _List_node_base *const Prev = this->_M_prev;
  this->_M_prev = Last->_M_prev;
  Last->_M_prev = First->_M_prev;
  First->_M_prev = Prev;
}

void _List_node_base::_M_hook(_List_node_base *const Position) noexcept {
  this->_M_next = Position;
  this->_M_prev = Position->_M_prev;
  Position->_M_prev->_M_next = this;
  Position->_M_prev = this;
}

void _List_node_base::_M_unhook() noexcept {
  _List_node_base *const Next = this->_M_next;
  _List_node_base *const Prev = this->_M_prev;
  Prev->_M_next = Next;
  Next->_M_prev = Prev;
}

static const unsigned long PrimeList[] = {
#include "LinuxRuntimePrimes.inc"
};

std::size_t _Prime_rehash_policy::_M_next_bkt(std::size_t N) const {
  static const unsigned char FastBuckets[] = {2, 2, 2,  3,  5,  5,  7,
                                              7, 11, 11, 11, 11, 13, 13};
  if (N < sizeof(FastBuckets)) {
    if (N == 0)
      return 1; // No resize until the first insertion allocates.
    _M_next_resize = std::size_t(
        __builtin_floor(FastBuckets[N] * double(_M_max_load_factor)));
    return FastBuckets[N];
  }
  // The search leaves out the last prime, so that a count beyond the
  // second-to-last ends at the last.
  constexpr std::size_t PrimeCount =
      sizeof(PrimeList) / sizeof(PrimeList[0]) - 1;
  const unsigned long *Last = PrimeList + PrimeCount - 1;
  const unsigned long *Next = std::lower_bound(PrimeList + 6, Last, N);
  if (Next == Last)
    _M_next_resize = std::size_t(-1);
  else
    _M_next_resize =
        std::size_t(__builtin_floor(*Next * double(_M_max_load_factor)));
  return *Next;
}

std::pair<bool, std::size_t>
_Prime_rehash_policy::_M_need_rehash(std::size_t BucketCount,
                                     std::size_t ElementCount,
                                     std::size_t Inserted) const {
  if (ElementCount + Inserted <= _M_next_resize)
    return {false, 0};
  // A next resize of 0: nothing allocated yet, so start at 11 buckets.
  double MinBuckets =
      std::max<std::size_t>(ElementCount + Inserted, _M_next_resize ? 0 : 11) /
      double(_M_max_load_factor);
  if (MinBuckets >= BucketCount)
    return {true, _M_next_bkt(std::max<std::size_t>(
                      std::size_t(__builtin_floor(MinBuckets)) + 1,
                      BucketCount * _S_growth_factor))};
  _M_next_resize =
      std::size_t(__builtin_floor(BucketCount * double(_M_max_load_factor)));
  return {false, 0};
}

} // namespace __detail

bool _Sp_make_shared_tag::_S_eq(const type_info &Type) noexcept {
  return strcmp(Type.name(), "St19_Sp_make_shared_tag") == 0;
}

inline namespace _V2 {

namespace {
std::string errorMessage(int Error) {
  char Buffer[128];
  return strerror_r(Error, Buffer, sizeof(Buffer));
}

struct GenericCategory final : error_category {
  const char *name() const noexcept override { return "generic"; }
  std::string message(int Error) const override { return errorMessage(Error); }
};

/// errno values, so every condition of a system error is the generic one
/// with its value (the standard's errc values are all errno's).
struct SystemCategory final : error_category {
  const char *name() const noexcept override { return "system"; }
  std::string message(int Error) const override { return errorMessage(Error); }
  error_condition default_error_condition(int Error) const noexcept override {
    return error_condition(Error, generic_category());
  }
};

[[clang::no_destroy]] const GenericCategory TheGenericCategory;
[[clang::no_destroy]] const SystemCategory TheSystemCategory;
} // namespace

error_category::~error_category() = default;

__cow_string error_category::_M_message(int) const {
  __builtin_trap(); // Only libstdc++'s old-ABI std::string calls it.
}

error_condition error_category::default_error_condition(int Value) const
    noexcept {
  return error_condition(Value, *this);
}

bool error_category::equivalent(int Value,
                                const error_condition &Condition) const
    noexcept {
  return default_error_condition(Value) == Condition;
}

bool error_category::equivalent(const error_code &Code, int Value) const
    noexcept {
  return *this == Code.category() && Code.value() == Value;
}

const error_category &generic_category() noexcept {
  return TheGenericCategory;
}

const error_category &system_category() noexcept { return TheSystemCategory; }

} // namespace _V2

namespace chrono {
inline namespace _V2 {
system_clock::time_point system_clock::now() noexcept {
  timespec Now;
  clock_gettime(CLOCK_REALTIME, &Now);
  return time_point(duration(chrono::seconds(Now.tv_sec) +
                             chrono::nanoseconds(Now.tv_nsec)));
}

steady_clock::time_point steady_clock::now() noexcept {
  timespec Now;
  clock_gettime(CLOCK_MONOTONIC, &Now);
  return time_point(duration(chrono::seconds(Now.tv_sec) +
                             chrono::nanoseconds(Now.tv_nsec)));
}
} // namespace _V2
} // namespace chrono

// std::thread on pthreads, as libstdc++'s thread.cc.
thread::_State::~_State() = default;

static void *runThread(void *State) {
  unique_ptr<thread::_State> Owned(static_cast<thread::_State *>(State));
  Owned->_M_run();
  return nullptr;
}

void thread::_M_start_thread(_State_ptr State, void (*)()) {
  if (int Error = pthread_create(&_M_id._M_thread, nullptr, runThread,
                                 State.get()))
    __throw_system_error(Error);
  State.release();
}

void thread::join() {
  int Error = EINVAL;
  if (_M_id != id())
    Error = pthread_join(_M_id._M_thread, nullptr);
  if (Error)
    __throw_system_error(Error);
  _M_id = id();
}

void thread::detach() {
  int Error = EINVAL;
  if (_M_id != id())
    Error = pthread_detach(_M_id._M_thread);
  if (Error)
    __throw_system_error(Error);
  _M_id = id();
}

unsigned int thread::hardware_concurrency() noexcept {
  int Count = get_nprocs();
  return Count > 0 ? unsigned(Count) : 0;
}

condition_variable::condition_variable() noexcept = default;
condition_variable::~condition_variable() noexcept = default;
void condition_variable::notify_one() noexcept { _M_cond.notify_one(); }
void condition_variable::notify_all() noexcept { _M_cond.notify_all(); }
void condition_variable::wait(unique_lock<mutex> &Lock) {
  _M_cond.wait(*Lock.mutex());
}

} // namespace std

// The C++ ABI.
extern "C" {

void __cxa_pure_virtual() {
  writeError("pure virtual method called\n");
  std::terminate();
}

/// Thread-safe initialization of function-local statics: the guard's first
/// byte is set once the object is initialized (the compiler tests it inline),
/// its second while a thread initializes it.
static pthread_mutex_t GuardLock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t GuardDone = PTHREAD_COND_INITIALIZER;

int __cxa_guard_acquire(uint64_t *Guard) {
  auto *Bytes = reinterpret_cast<unsigned char *>(Guard);
  if (__atomic_load_n(Bytes, __ATOMIC_ACQUIRE))
    return 0;
  pthread_mutex_lock(&GuardLock);
  for (;;) {
    if (__atomic_load_n(Bytes, __ATOMIC_RELAXED)) {
      pthread_mutex_unlock(&GuardLock);
      return 0;
    }
    if (!Bytes[1]) {
      Bytes[1] = 1; // This thread initializes.
      pthread_mutex_unlock(&GuardLock);
      return 1;
    }
    pthread_cond_wait(&GuardDone, &GuardLock);
  }
}

void __cxa_guard_release(uint64_t *Guard) {
  auto *Bytes = reinterpret_cast<unsigned char *>(Guard);
  pthread_mutex_lock(&GuardLock);
  Bytes[1] = 0;
  __atomic_store_n(Bytes, 1, __ATOMIC_RELEASE);
  pthread_cond_broadcast(&GuardDone);
  pthread_mutex_unlock(&GuardLock);
}

void __cxa_guard_abort(uint64_t *Guard) {
  auto *Bytes = reinterpret_cast<unsigned char *>(Guard);
  pthread_mutex_lock(&GuardLock);
  Bytes[1] = 0;
  pthread_cond_broadcast(&GuardDone);
  pthread_mutex_unlock(&GuardLock);
}

/// thread_local destructors, through glibc as libsupc++ registers them.
int __cxa_thread_atexit(void (*Destructor)(void *), void *Object,
                        void *Handle) {
  return __cxa_thread_atexit_impl(Destructor, Object, Handle);
}

} // extern "C"
