//===- llvm/Support/type_traits.h - Simplfied type traits -------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The type traits of the ADT and Support base layer, on the compiler's
// builtins: the <type_traits> and <utility> subset the base layer uses, under
// the standard names in namespace llvm, and LLVM's own additions.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_SUPPORT_TYPE_TRAITS_H
#define LLVM_SUPPORT_TYPE_TRAITS_H

#include "llvm/Support/Freestanding.h"

namespace llvm {

template <typename T, T V> struct integral_constant {
  static constexpr T value = V;
  using value_type = T;
  using type = integral_constant;
  constexpr operator value_type() const noexcept { return value; }
  constexpr value_type operator()() const noexcept { return value; }
};
template <bool B> using bool_constant = integral_constant<bool, B>;
using true_type = bool_constant<true>;
using false_type = bool_constant<false>;

template <bool B, typename T = void> struct enable_if {};
template <typename T> struct enable_if<true, T> {
  using type = T;
};
template <bool B, typename T = void>
using enable_if_t = typename enable_if<B, T>::type;

template <bool B, typename T, typename F> struct conditional {
  using type = T;
};
template <typename T, typename F> struct conditional<false, T, F> {
  using type = F;
};
template <bool B, typename T, typename F>
using conditional_t = typename conditional<B, T, F>::type;

template <typename...> using void_t = void;

template <typename T> using remove_reference_t = __remove_reference_t(T);
template <typename T> using remove_cv_t = __remove_cv(T);
template <typename T> using remove_const_t = __remove_const(T);
template <typename T> using remove_pointer_t = __remove_pointer(T);
template <typename T> using add_pointer_t = __add_pointer(T);
template <typename T> using decay_t = __decay(T);
template <typename T> using make_unsigned_t = __make_unsigned(T);
template <typename T> using make_signed_t = __make_signed(T);
template <typename T> using underlying_type_t = __underlying_type(T);

template <typename T> struct remove_cvref {
  using type = __remove_cvref(T);
};
template <typename T> using remove_cvref_t = __remove_cvref(T);

template <typename T> struct type_identity {
  using type = T;
};
/// A non-deduced context, as std::type_identity_t.
template <typename T> using type_identity_t = typename type_identity<T>::type;

/// The largest value of integral type \p T, as std::numeric_limits<T>::max().
template <typename T> constexpr T maxValue() {
  static_assert(__is_integral(T), "maxValue needs an integral type");
  if constexpr (T(-1) < T(0))
    return T(static_cast<__make_unsigned(T)>(~0ULL) >> 1);
  else
    return T(~T(0));
}

/// The smallest value of integral type \p T, as std::numeric_limits<T>::min().
template <typename T> constexpr T minValue() {
  static_assert(__is_integral(T), "minValue needs an integral type");
  if constexpr (T(-1) < T(0))
    return T(-maxValue<T>() - 1);
  else
    return T(0);
}

/// \p T, named so that it depends on \p Dep: a template can then use T before
/// T is complete, as long as it is complete where the template is
/// instantiated.
template <typename Dep, typename T> struct DependentType {
  using type = T;
};

template <typename T, typename U>
inline constexpr bool is_same_v = __is_same(T, U);
template <typename T, typename U>
struct is_same : bool_constant<__is_same(T, U)> {};
template <typename T> inline constexpr bool is_void_v = __is_void(T);
template <typename T> inline constexpr bool is_integral_v = __is_integral(T);
template <typename T>
inline constexpr bool is_floating_point_v = __is_floating_point(T);
template <typename T>
inline constexpr bool is_arithmetic_v = __is_arithmetic(T);
template <typename T> inline constexpr bool is_signed_v = __is_signed(T);
template <typename T> inline constexpr bool is_unsigned_v = __is_unsigned(T);
template <typename T> inline constexpr bool is_pointer_v = __is_pointer(T);
template <typename T> inline constexpr bool is_reference_v = __is_reference(T);
template <typename T>
inline constexpr bool is_lvalue_reference_v = __is_lvalue_reference(T);
template <typename T> inline constexpr bool is_const_v = __is_const(T);
template <typename T> inline constexpr bool is_array_v = __is_array(T);
template <typename T> inline constexpr bool is_function_v = __is_function(T);
template <typename T> inline constexpr bool is_enum_v = __is_enum(T);
template <typename T> inline constexpr bool is_class_v = __is_class(T);
template <typename T> inline constexpr bool is_empty_v = __is_empty(T);
template <typename T>
inline constexpr bool is_polymorphic_v = __is_polymorphic(T);
template <typename T> inline constexpr bool is_scalar_v = __is_scalar(T);
template <typename B, typename D>
inline constexpr bool is_base_of_v = __is_base_of(B, D);
template <typename From, typename To>
inline constexpr bool is_convertible_v = __is_convertible(From, To);
template <typename T, typename... Args>
inline constexpr bool is_constructible_v = __is_constructible(T, Args...);
template <typename T, typename U>
inline constexpr bool is_assignable_v = __is_assignable(T, U);
template <typename T>
inline constexpr bool is_trivially_copyable_v = __is_trivially_copyable(T);
template <typename T>
inline constexpr bool is_trivially_destructible_v =
    __is_trivially_destructible(T);
template <typename T>
inline constexpr bool is_trivially_default_constructible_v =
    __is_trivially_constructible(T);
template <typename T>
inline constexpr bool is_trivially_copy_constructible_v =
    __is_trivially_constructible(T, const T &);
template <typename T>
inline constexpr bool is_trivially_move_constructible_v =
    __is_trivially_constructible(T, T &&);
template <typename T>
inline constexpr bool is_trivially_copy_assignable_v =
    __is_trivially_assignable(T &, const T &);
template <typename T>
inline constexpr bool is_trivially_move_assignable_v =
    __is_trivially_assignable(T &, T &&);

/// Declared only, for unevaluated operands, as std::declval.
template <typename T> __add_rvalue_reference(T) declval() noexcept;

template <typename T, T... Ints> struct integer_sequence {
  using value_type = T;
  static constexpr size_t size() noexcept { return sizeof...(Ints); }
};
template <size_t... Ints>
using index_sequence = integer_sequence<size_t, Ints...>;
template <typename T, T N>
using make_integer_sequence = __make_integer_seq<integer_sequence, T, N>;
template <size_t N>
using make_index_sequence = make_integer_sequence<size_t, N>;
template <typename... Ts>
using index_sequence_for = make_index_sequence<sizeof...(Ts)>;

namespace detail {
/// A std::pair or a type like it: an instance of a two-parameter template
/// whose first_type and second_type are its arguments.
template <typename P, typename = void> inline constexpr bool IsPair = false;
template <template <typename, typename> class Tmpl, typename A, typename B>
inline constexpr bool
    IsPair<Tmpl<A, B>,
           enable_if_t<is_same_v<typename Tmpl<A, B>::first_type, A> &&
                       is_same_v<typename Tmpl<A, B>::second_type, B>>> = true;
/// A std::tuple or a type like it: an instance of a template of types whose
/// std::tuple_size (the structured binding protocol) is its number of
/// arguments, and not a pair. get<I>(T) finds its elements.
template <typename T, typename = void> inline constexpr bool IsTuple = false;
template <template <typename...> class Tmpl, typename... Ts>
inline constexpr bool
    IsTuple<Tmpl<Ts...>,
            void_t<decltype(sizeof(std::tuple_size<Tmpl<Ts...>>))>> =
        std::tuple_size<Tmpl<Ts...>>::value == sizeof...(Ts) &&
        !IsPair<Tmpl<Ts...>>;

/// A std::string or std::string_view of char or a type like it: traits_type,
/// data() and size().
template <typename T, typename = void>
inline constexpr bool IsCharString = false;
template <typename T>
inline constexpr bool IsCharString<
    T, void_t<typename T::traits_type, decltype(declval<const T &>().data()),
              decltype(declval<const T &>().size())>> =
    is_same_v<typename T::traits_type::char_type, char>;
/// Of those, a std::string_view: one without an allocator.
template <typename T, typename = void>
inline constexpr bool IsCharStringView = IsCharString<T>;
template <typename T>
inline constexpr bool IsCharStringView<T, void_t<typename T::allocator_type>> =
    false;

/// A std::optional or a type like it: value_type, has_value(), value_or()
/// and reset().
template <typename T, typename = void> inline constexpr bool IsOptional = false;
template <typename T>
inline constexpr bool IsOptional<
    T, void_t<typename T::value_type,
              decltype(declval<const T &>().has_value()),
              decltype(declval<const T &>().value_or(
                  declval<typename T::value_type>())),
              decltype(declval<T &>().reset())>> = true;

/// The iterator category of a pointer or an iterator class, as
/// std::iterator_traits<Iterator>::iterator_category.
template <typename Iterator, typename = void> struct IteratorCategory {};
template <typename T> struct IteratorCategory<T *> {
  using type = std::random_access_iterator_tag;
};
template <typename Iterator>
struct IteratorCategory<Iterator,
                        void_t<typename Iterator::iterator_category>> {
  using type = typename Iterator::iterator_category;
};

/// The member types of an iterator, as std::iterator_traits<Iterator>: a
/// pointer's, or those an iterator class declares (all five, or none).
template <typename Iterator, typename = void> struct IteratorTraits {};
template <typename T> struct IteratorTraits<T *> {
  using iterator_category = std::random_access_iterator_tag;
  using value_type = remove_cv_t<T>;
  using difference_type = ptrdiff_t;
  using pointer = T *;
  using reference = T &;
};
template <typename Iterator>
struct IteratorTraits<
    Iterator, void_t<typename Iterator::iterator_category,
                     typename Iterator::value_type,
                     typename Iterator::difference_type,
                     typename Iterator::pointer,
                     typename Iterator::reference>> {
  using iterator_category = typename Iterator::iterator_category;
  using value_type = typename Iterator::value_type;
  using difference_type = typename Iterator::difference_type;
  using pointer = typename Iterator::pointer;
  using reference = typename Iterator::reference;
};

/// The order of the standard category tags, which may be incomplete here:
/// each one derives from the ones below it. 0 for another type.
template <typename Tag>
inline constexpr int IteratorTagRank =
    __is_same(Tag, std::output_iterator_tag)          ? -1
    : __is_same(Tag, std::input_iterator_tag)         ? 1
    : __is_same(Tag, std::forward_iterator_tag)       ? 2
    : __is_same(Tag, std::bidirectional_iterator_tag) ? 3
    : __is_same(Tag, std::random_access_iterator_tag) ? 4
                                                      : 0;

/// Whether the category \p Category is \p Tag or derives from it, as
/// std::is_convertible of the category to the tag.
template <class Category, class Tag, int Rank = IteratorTagRank<Category>>
inline constexpr bool CategoryIs = Rank >= IteratorTagRank<Tag>;
template <class Category, class Tag>
inline constexpr bool CategoryIs<Category, Tag, 0> =
    __is_base_of(Tag, Category);

template <class Iterator, class Tag, typename = void>
inline constexpr bool HasIteratorTag = false;
template <class Iterator, class Tag>
inline constexpr bool
    HasIteratorTag<Iterator, Tag,
                   void_t<typename IteratorCategory<Iterator>::type>> =
        CategoryIs<typename IteratorCategory<Iterator>::type, Tag>;

/// The number of elements in [I, E), as std::distance.
template <class Iterator> size_t distance(Iterator I, Iterator E) {
  if constexpr (HasIteratorTag<Iterator, std::random_access_iterator_tag>) {
    return E - I;
  } else {
    size_t N = 0;
    for (; I != E; ++I)
      ++N;
    return N;
  }
}

/// Declared only, so that get<I>(Tuple) is a call that finds the tuple's get
/// by argument-dependent lookup.
template <size_t I> void get() = delete;
} // end namespace detail

namespace detail {
template <class, template <class...> class Op, class... Args> struct detector {
  using value_t = false_type;
};
template <template <class...> class Op, class... Args>
struct detector<void_t<Op<Args...>>, Op, Args...> {
  using value_t = true_type;
};
} // end namespace detail

/// Detects if a given trait holds for some set of arguments 'Args'.
/// For example, the given trait could be used to detect if a given type
/// has a copy assignment operator:
///   template<class T>
///   using has_copy_assign_t = decltype(llvm::declval<T&>()
///                                                 = llvm::declval<const T&>());
///   bool fooHasCopyAssign = is_detected<has_copy_assign_t, FooClass>::value;
template <template <class...> class Op, class... Args>
using is_detected = typename detail::detector<void, Op, Args...>::value_t;

/// Metafunction that determines whether the given type is either an
/// integral type or an enumeration type, including enum classes.
///
/// Note that this accepts potentially more integral types than is_integral
/// because it is based on being implicitly convertible to an integral type.
/// Also note that enum classes aren't implicitly convertible to integral types,
/// the value may therefore need to be explicitly converted before being used.
template <typename T> class is_integral_or_enum {
  using UnderlyingT = remove_reference_t<T>;

public:
  static const bool value =
      !__is_class(UnderlyingT) && // Filter conversion operators.
      !__is_pointer(UnderlyingT) && !__is_floating_point(UnderlyingT) &&
      (__is_enum(UnderlyingT) ||
       __is_convertible(UnderlyingT, unsigned long long));
};

/// If T is a pointer, just return it. If it is not, return T&.
template <typename T> struct add_lvalue_reference_if_not_pointer {
  using type = conditional_t<__is_pointer(T), T, T &>;
};

/// If T is a pointer to X, return a pointer to const X. If it is not,
/// return const T.
template <typename T> struct add_const_past_pointer {
  using type =
      conditional_t<__is_pointer(T), const remove_pointer_t<T> *, const T>;
};

template <typename T> struct const_pointer_or_const_ref {
  using type = conditional_t<__is_pointer(T),
                             typename add_const_past_pointer<T>::type, const T &>;
};

} // namespace llvm

#endif // LLVM_SUPPORT_TYPE_TRAITS_H
