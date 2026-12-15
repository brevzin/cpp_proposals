---
title: "Emitting messages at compile time"
document: P2758R6
date: today
audience: CWG, LEWG
author:
    - name: Barry Revzin
      email: <barry.revzin@gmail.com>
toc: true
tag: constexpr
status: progress
---

# Revision History {- .unlisted .collapsed}

For R6:

* Changed `constexpr_error_str` to `[[noreturn]] consteval void consteval_error_str(...)` (see [constexpr or consteval?](#constexpr-or-consteval)).
* Reworked the wording in terms of [constexpr-erroneous evaluations](#constexpr-erroneous-evaluations) rather than values. Evaluation stops at the first error. The error itself doesn't cause a fallback to dynamic initialization or trigger immediate escalation.
* Moved the utilities into [`<debugging>`](#what-header).
* Added [implementation experience](#implementation-experience) with GCC and Clang and discussed [diagnostic ordering](#ordering-in-diagnostics).

For [@P2758R5]: wording. Re-targeting towards LWG. Adding `u8string_view` overloads per SG16 request, rebased wording on working draft.

For [@P2758R4]: wording. Re-targeting towards CWG and LEWG. Introduced concept of constexpr-erroneous both for proper wording and to handle an escalating issue.

For [@P2758R3]: Clean-up the paper to account for other papers ([@P2741R3] and [@P2738R1]) being adopted. More discussion of tags, which are added to every API. Expanding wording.

For [@P2758R2]: clarify the section about [SFINAE-friendliness](#errors-in-constraints), reduced the API to just one error function, and adding a [warning API](#warnings-and-tagging) as well.

For [@P2758R1]: [@P2758R0] and [@P2741R0] were published at the same time and had a lot of overlap. Since then, [@P2741R3] was adopted. As such, this paper no longer needs to propose the same thing. That part of the paper has been removed. This revision now only adds library functions that emit messages at compile time.

# Introduction

Currently, our ability to provide diagnostics to users is pretty limited. There are two ways that libraries can provide diagnostics to users right now.

First, there is `static_assert`. At the time of writing the initial revision of this paper, `static_assert` was limited to only accepting a string literal. However, since then, [@P2741R3] has been adopted for C++26, which allows user-generated messages. That is a fantastic improvement.

The second way is via forced constant evaluation failures. Consider the example:

::: std
```cpp
auto f() -> std::string {
    return std::format("{} {:d}", 5, "not a number");
}
```
:::

One of the cool things about `std::format` is that the format string is checked at compile time. The above is ill-formed because `d` is not a valid format specifier for `const char*`. Here are the diagnostics I got when I first wrote this paper in January 2023:

* MSVC (with `{fmt}`):
  ```
  <source>(6): error C7595: 'fmt::v9::basic_format_string<char,int,const char (&)[13]>::basic_format_string': call to immediate function is not a constant expression
  C:\data\libraries\installed\x64-windows\include\fmt\core.h(2839): note: failure was caused by call of undefined function or one not declared 'constexpr'
  C:\data\libraries\installed\x64-windows\include\fmt\core.h(2839): note: see usage of 'fmt::v9::detail::error_handler::on_error'
  ```
* GCC
  ```
  /opt/compiler-explorer/gcc-trunk-20230108/include/c++/13.0.0/format: In function 'std::string f()':
  <source>:6:23:   in 'constexpr' expansion of 'std::basic_format_string<char, int, const char (&)[13]>("{} {:d}")'
  /opt/compiler-explorer/gcc-trunk-20230108/include/c++/13.0.0/format:3634:19:   in 'constexpr' expansion of '__scanner.std::__format::_Checking_scanner<char, int, char [13]>::<anonymous>.std::__format::_Scanner<char>::_M_scan()'
  /opt/compiler-explorer/gcc-trunk-20230108/include/c++/13.0.0/format:3448:30:   in 'constexpr' expansion of '((std::__format::_Scanner<char>*)this)->std::__format::_Scanner<char>::_M_on_replacement_field()'
  /opt/compiler-explorer/gcc-trunk-20230108/include/c++/13.0.0/format:3500:15:   in 'constexpr' expansion of '((std::__format::_Scanner<char>*)this)->std::__format::_Scanner<char>::_M_format_arg(__id)'
  /opt/compiler-explorer/gcc-trunk-20230108/include/c++/13.0.0/format:3572:33:   in 'constexpr' expansion of '((std::__format::_Checking_scanner<char, int, char [13]>*)this)->std::__format::_Checking_scanner<char, int, char [13]>::_M_parse_format_spec<int, char [13]>(__id)'
  /opt/compiler-explorer/gcc-trunk-20230108/include/c++/13.0.0/format:3589:36:   in 'constexpr' expansion of '((std::__format::_Checking_scanner<char, int, char [13]>*)this)->std::__format::_Checking_scanner<char, int, char [13]>::_M_parse_format_spec<char [13]>((__id - 1))'
  /opt/compiler-explorer/gcc-trunk-20230108/include/c++/13.0.0/format:3586:40:   in 'constexpr' expansion of '__f.std::formatter<char [13], char>::parse(((std::__format::_Checking_scanner<char, int, char [13]>*)this)->std::__format::_Checking_scanner<char, int, char [13]>::<anonymous>.std::__format::_Scanner<char>::_M_pc)'
  /opt/compiler-explorer/gcc-trunk-20230108/include/c++/13.0.0/format:1859:26:   in 'constexpr' expansion of '((std::formatter<char [13], char>*)this)->std::formatter<char [13], char>::_M_f.std::__format::__formatter_str<char>::parse((* & __pc))'
  /opt/compiler-explorer/gcc-trunk-20230108/include/c++/13.0.0/format:823:48: error: call to non-'constexpr' function 'void std::__format::__failed_to_parse_format_spec()'
    823 |         __format::__failed_to_parse_format_spec();
        |         ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~^~
  /opt/compiler-explorer/gcc-trunk-20230108/include/c++/13.0.0/format:185:3: note: 'void std::__format::__failed_to_parse_format_spec()' declared here
    185 |   __failed_to_parse_format_spec()
        |   ^~~~~~~~~~~~~~~~~~~~~~~~~~~~~
  ```
* Clang (with libstdc++; libc++ didn't implement `<format>` yet):
  ```
  <source>:6:24: error: call to consteval function 'std::basic_format_string<char, int, const char (&)[13]>::basic_format_string<char[8]>' is not a constant expression
      return std::format("{} {:d}", 5, "not a number");
                         ^
  /opt/compiler-explorer/gcc-snapshot/lib/gcc/x86_64-linux-gnu/13.0.0/../../../../include/c++/13.0.0/format:823:2: note: non-constexpr function '__failed_to_parse_format_spec' cannot be used in a constant expression
          __format::__failed_to_parse_format_spec();
          ^
  /opt/compiler-explorer/gcc-snapshot/lib/gcc/x86_64-linux-gnu/13.0.0/../../../../include/c++/13.0.0/format:1859:21: note: in call to '&__f._M_f->parse(__scanner._Scanner::_M_pc)'
        { return _M_f.parse(__pc); }
                      ^
  /opt/compiler-explorer/gcc-snapshot/lib/gcc/x86_64-linux-gnu/13.0.0/../../../../include/c++/13.0.0/format:3586:35: note: in call to '&__f->parse(__scanner._Scanner::_M_pc)'
                this->_M_pc.advance_to(__f.parse(this->_M_pc));
                                           ^
  /opt/compiler-explorer/gcc-snapshot/lib/gcc/x86_64-linux-gnu/13.0.0/../../../../include/c++/13.0.0/format:3589:6: note: in call to '&__scanner->_M_parse_format_spec(0)'
              _M_parse_format_spec<_Tail...>(__id - 1);
              ^
  /opt/compiler-explorer/gcc-snapshot/lib/gcc/x86_64-linux-gnu/13.0.0/../../../../include/c++/13.0.0/format:3572:3: note: in call to '&__scanner->_M_parse_format_spec(1)'
                  _M_parse_format_spec<_Args...>(__id);
                  ^
  /opt/compiler-explorer/gcc-snapshot/lib/gcc/x86_64-linux-gnu/13.0.0/../../../../include/c++/13.0.0/format:3500:2: note: in call to '&__scanner->_M_format_arg(1)'
          _M_format_arg(__id);
          ^
  /opt/compiler-explorer/gcc-snapshot/lib/gcc/x86_64-linux-gnu/13.0.0/../../../../include/c++/13.0.0/format:3448:7: note: in call to '&__scanner->_M_on_replacement_field()'
                      _M_on_replacement_field();
                      ^
  /opt/compiler-explorer/gcc-snapshot/lib/gcc/x86_64-linux-gnu/13.0.0/../../../../include/c++/13.0.0/format:3634:12: note: in call to '&__scanner->_M_scan()'
          __scanner._M_scan();
                    ^
  <source>:6:24: note: in call to 'basic_format_string("{} {:d}")'
      return std::format("{} {:d}", 5, "not a number");
                         ^
  /opt/compiler-explorer/gcc-snapshot/lib/gcc/x86_64-linux-gnu/13.0.0/../../../../include/c++/13.0.0/format:185:3: note: declared here
    __failed_to_parse_format_spec()
    ^
  ```
* GCC, using `{fmt}` trunk instead of libstdc++:
  ```
  /opt/compiler-explorer/libs/fmt/trunk/include/fmt/core.h: In function 'std::string f()':
  <source>:6:23:   in 'constexpr' expansion of 'fmt::v9::basic_format_string<char, int, const char (&)[13]>("{} {:d}")'
  /opt/compiler-explorer/libs/fmt/trunk/include/fmt/core.h:2847:40:   in 'constexpr' expansion of 'fmt::v9::detail::parse_format_string<true, char, format_string_checker<char, int, char [13]> >(((fmt::v9::basic_format_string<char, int, const char (&)[13]>*)this)->fmt::v9::basic_format_string<char, int, const char (&)[13]>::str_, fmt::v9::detail::format_string_checker<char, int, char [13]>(fmt::v9::basic_string_view<char>(((const char*)s))))'
  /opt/compiler-explorer/libs/fmt/trunk/include/fmt/core.h:2583:44:   in 'constexpr' expansion of 'fmt::v9::detail::parse_replacement_field<char, format_string_checker<char, int, char [13]>&>((p + -1), end, (* & handler))'
  /opt/compiler-explorer/libs/fmt/trunk/include/fmt/core.h:2558:38:   in 'constexpr' expansion of '(& handler)->fmt::v9::detail::format_string_checker<char, int, char [13]>::on_format_specs(adapter.fmt::v9::detail::parse_replacement_field<char, format_string_checker<char, int, char [13]>&>(const char*, const char*, format_string_checker<char, int, char [13]>&)::id_adapter::arg_id, (begin + 1), end)'
  /opt/compiler-explorer/libs/fmt/trunk/include/fmt/core.h:2727:51:   in 'constexpr' expansion of '((fmt::v9::detail::format_string_checker<char, int, char [13]>*)this)->fmt::v9::detail::format_string_checker<char, int, char [13]>::parse_funcs_[id](((fmt::v9::detail::format_string_checker<char, int, char [13]>*)this)->fmt::v9::detail::format_string_checker<char, int, char [13]>::context_)'
  /opt/compiler-explorer/libs/fmt/trunk/include/fmt/core.h:2641:17:   in 'constexpr' expansion of 'f.fmt::v9::formatter<const char*, char, void>::parse<fmt::v9::detail::compile_parse_context<char> >((* & ctx))'
  /opt/compiler-explorer/libs/fmt/trunk/include/fmt/core.h:2784:35:   in 'constexpr' expansion of 'fmt::v9::detail::parse_format_specs<char>((& ctx)->fmt::v9::detail::compile_parse_context<char>::<anonymous>.fmt::v9::basic_format_parse_context<char>::begin(), (& ctx)->fmt::v9::detail::compile_parse_context<char>::<anonymous>.fmt::v9::basic_format_parse_context<char>::end(), ((fmt::v9::formatter<const char*, char, void>*)this)->fmt::v9::formatter<const char*, char, void>::specs_, ctx.fmt::v9::detail::compile_parse_context<char>::<anonymous>, type)'
  /opt/compiler-explorer/libs/fmt/trunk/include/fmt/core.h:2468:37:   in 'constexpr' expansion of 'parse_presentation_type.fmt::v9::detail::parse_format_specs<char>(const char*, const char*, dynamic_format_specs<>&, fmt::v9::basic_format_parse_context<char>&, type)::<unnamed struct>::operator()(fmt::v9::presentation_type::dec, ((int)integral_set))'
  /opt/compiler-explorer/libs/fmt/trunk/include/fmt/core.h:2395:49: error: call to non-'constexpr' function 'void fmt::v9::detail::throw_format_error(const char*)'
   2395 |       if (!in(arg_type, set)) throw_format_error("invalid format specifier");
        |                               ~~~~~~~~~~~~~~~~~~^~~~~~~~~~~~~~~~~~~~~~~~~~~~
  /opt/compiler-explorer/libs/fmt/trunk/include/fmt/core.h:646:27: note: 'void fmt::v9::detail::throw_format_error(const char*)' declared here
    646 | FMT_NORETURN FMT_API void throw_format_error(const char* message);
        |                           ^~~~~~~~~~~~~~~~~~
  ```

All the compilers reject the code, which is good. MSVC gives you no information at all. Clang indicates that there's something wrong with some format spec, but doesn't show enough information to know what types are involved (is it the `5` or the `"not a number"`?). GCC does the best in that you can actually tell that the problem argument is a `char[13]` (if you really carefully peruse the compile error), but otherwise all you know is that there's _something_ wrong with the format spec.

This isn't a standard library implementation problem - the error GCC gives when using `{fmt}` isn't any better. If you carefully browse the message, you can see that it's the `const char*` specifier that's the problem, but otherwise all you know is that it's invalid.

The library has to arrange for constant evaluation to fail, for instance by invoking an undefined function or letting an exception escape. But there's no way to ask the compiler to show the user the format string and point to the offending character.

Imagine how much easier this would be for the end-user to determine the problem and then fix if the compiler error you got was something like this:

::: std
```
format("{} {:d}", int, const char*)
             ^         ^
'd' is an invalid type specifier for arguments of type 'const char*'
```
:::

That message might not be perfect, but it's overwhelmingly better than any of the above. I'd like the library author to be able to write it.

## General compile-time debugging

So far, I've been talking about emitting a compile error with a rich diagnostic message. But sometimes we don't want to emit an _error_, we just want to emit _some information_.

When it comes to runtime programming, there are several mechanisms we have for debugging code. For instance, you could use a debugger to step through it or you could litter your code with print statements. When it comes to _compile-time_ programming, we don't have a portable way to do either. But it would be incredibly useful to be able to litter our code with _compile-time_ print statements. This was the initial selling point of Circle: want compile-time prints? That's just `@meta printf`.

There's simply no way I'm aware of today to emit messages at compile-time other than forcing a compile error, and even those (as hinted at above) are highly limited.

## Prior Work

[@N4433] previously proposed extending `static_assert` to support arbitrary constant expressions. That paper was discussed in [Lenexa in 2015](https://wiki.edg.com/bin/view/Wg21lenexa/N4433). The minutes indicate that there was concern about simply being able to implement a useful `format` in `constexpr` (`{fmt}` was just v1.1.0 at the time). Nevertheless, the paper was well received, with a vote of 12-3-9-1-0 to continue work on the proposal. Today, we know we can implement a useful `format` in `constexpr`. We already have it!

[@P0596R1] previously proposed adding `std::constexpr_trace` and `std::constexpr_assert` facilities - the former as a useful compile-time print and the latter as a useful compile-time assertion to emit a useful message. That paper was discussed in [Belfast in 2019](https://wiki.edg.com/bin/view/Wg21belfast/SG7notesP0596R1), where these two facilities were very popular (16-8-1-0-0 for compile-time print and 6-14-2-0-0 for compile-time assertion). The rest of the discussion was about broader compilation models that aren't strictly related to these two.

In short, the facilities I'm reviving here were previously discussed and received _extremely favorably_. 15-1, 24-0, and 20-0. It's just that then the papers disappeared, so I'm bringing them back.

# Improving compile-time diagnostics

Within `static_assert`, I'm not sure that we can adopt a `std::format()`-based API [^ynot]. But for compile-time diagnostics, I think we should. Now that we have `constexpr std::format` in C++26 ([@P3391R2]), we can provide an interface like this (see [below](#warnings-and-tagging) for the motivation for tagging):

[^ynot]: A previous revision of the paper [explained why](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2024/p2758r2.html#improving-static_assert): `static_assert(cond, "T{} must be valid expression")` is a valid assertion today. Adopting the `format` API would break this assertion - were it to fire. However, given that this is a static assertion, perhaps there's room to maneuver here.

::: std
```cpp
namespace std {
  template<class... Args>
    constexpr void constexpr_print(format_string<Args...> fmt, Args&&... args);
  template<class... Args>
    constexpr void constexpr_print($tag-string$, format_string<Args...> fmt, Args&&... args);
  template<class... Args>
    constexpr void constexpr_warning($tag-string$, format_string<Args...> fmt, Args&&... args);
  template<class... Args>
    [[noreturn]] consteval void consteval_error($tag-string$, format_string<Args...> fmt, Args&&... args);
}
```
:::

The formatted interface is the subject of [@P4364R0]{.title} (which still uses the R5 spelling and signature for the error function). This paper proposes the lower-level API that those facilities can be implemented on top of, and that users can call directly if they want to use something other than `std::format`. Omitting the `u8string_view` overloads:

::: std
```cpp
namespace std {
  constexpr void constexpr_print_str(string_view) noexcept;
  constexpr void constexpr_print_str($tag-string$, string_view) noexcept;
  constexpr void constexpr_warning_str($tag-string$, string_view) noexcept;
  [[noreturn]] consteval void consteval_error_str($tag-string$, string_view) noexcept;
}
```
:::

That is really the minimum necessary, and the nice `format` APIs can then trivially be implemented by invoking `std::format` and then passing in the resulting `std::string`.

But in order to talk about what these APIs actually do and what their effects are, we need to talk about a fairly complex concept: predictability.

## Predictability

[@P0596R1] talks about predictability introducing this example:

::: quote
```cpp
template<typename> constexpr int g() {
    std::__report_constexpr_value("in g()\n");
    return 42;
}

template<typename T> int f(T(*)[g<T>()]); // (1)
template<typename T> int f(T*);           // (2)
int r = f<void>(nullptr);
```

When the compiler resolves the call to `f` in this example, it substitutes `void` for `T` in both declarations
(1) and (2). However, for declaration (1), it is unspecified whether `g<void>()` will be invoked: The
compiler may decide to abandon the substitution as soon as it sees an attempt to create “an array of
void” (in which case the call to `g<void>` is not evaluated), or it may decide to finish parsing the array
declarator and evaluate the call to `g<void>` as part of that.

We can think of a few realistic ways to address/mitigate this issue:

1. Make attempts to trigger side-effects in expressions that are “tentatively evaluated” (such as the
ones happening during deduction) ill-formed with no diagnostic required (because we cannot
really require compilers to re-architect their deduction system to ensure that the side-effect trigger
is reached).
2. Make attempts to trigger side-effects in expressions that are “tentatively evaluated” cause the
expression to be non-constant. With our example that would mean that even a call
`f<int>(nullptr)` would find (1) to be nonviable because `g<int>()` doesn’t produce a
constant in that context.
3. Introduce a new special function to let the programmer control whether the side effect takes place
anyway. E.g., `std::is_tentatively_constant_evaluated()`. The specification
work for this is probably nontrivial and it would leave it unspecified whether the call to
`g<void>` is evaluated in our example.

We propose to follow option 2. Option 3 remains a possible evolution path in that case, but we prefer to
avoid the resulting subtleties if we can get away with it.
:::

As well as:

::: quote
There is another form of “tentative evaluation” that is worth noting. Consider:
```cpp
constexpr int g() {
    std::__report_constexpr_value("in g()\n");
    return 41;
}
int i = 1;
constexpr int h(int p) {
    return p == 0 ? i : 1;
}
int r = g()+h(0); // Not manifestly constant-evaluated but
                  // g() is typically tentatively evaluated.
int s = g()+1;    // To be discussed.
```

Here `g()+h(0)` is not a constant expression because `i` cannot be evaluated at compile time. However,
the compiler performs a “trial evaluation” of that expression to discover that. In order to comply with the
specification that `__report_constexpr_value` only produce the side effect if invoked as part of a
“manifestly constant-evaluated expression”, two implementation strategies are natural:

1. “Buffer” the side effects during the trial evaluation and “commit” them only if that evaluation
succeeds.
2. Disable the side effects during the trial evaluation and repeat the evaluation with side effects
enabled if the trial evaluation succeeds.

The second option is only viable because “output” as a side effect cannot be observed by the trial
evaluation. However, further on we will consider another class of side effects that can be observed within
the same evaluation that triggers them, and thus we do not consider option 2 a viable general
implementation strategy.

The first option is more generally applicable, but it may impose a significant toll on performance if the
amount of side effects that have to be “buffered” for a later “commit” is significant.

An alternative, therefore, might be to also consider the context of a non-constexpr variable initialization to
be “tentatively evaluated” and deem side-effects to be non-constant in that case (i.e., the same as proposed
for evaluations during deduction). In the example above, that means that `g()+1` would not be a constant
expression either (due to the potential side effect by `__report_constexpr_value` in an initializer
that is allowed to be non-constant) and thus `s` would not be statically initialized.
:::

Now, my guiding principle here is that if we take some code that currently works and does some constant evaluation, and add to that code a `constexpr_print` statement, the _only_ change in behavior should be the addition of output during compile time. For instance:

::: std
```cpp
constexpr auto f(int i) -> int {
    if consteval {
        std::constexpr_print("Called f({})\n", i);
    }
    return i;
}

int x = f(2);
```
:::

Without the `constexpr_print`, this variable is constant-initialized. With it, it should be too. It would be easier if you had to ask for constant initialization with `constinit` and otherwise there were no tentative evaluation. But that's not the language we have.

I think buffer-then-commit is the right approach. In the second example from [@P0596R1], we should get output for `s` but not for `r`.

In the first example, if we evaluate the array bound at all, that evaluation is manifestly constant-evaluated. It's just unspecified whether the call happens. So `f<void>(nullptr)` may or may not print `"in g()\n"`. That makes constexpr output less portable, but I don't think any of the alternatives are palatable.

## Predictability of Errors

An interesting follow-on is what happens here:

::: std
```cpp
constexpr int data[3] = {1, 4, 9};

constexpr auto f(int i) -> int {
    if (i < 0) {
        if consteval {
            std::consteval_error_str("negative-index", "cannot invoke f with a negative number");
        }
    }
    return data[i];
}

constexpr int a = f(-1);
int b = f(-1);
```
:::

Basically the question is: what are the actual semantics of `consteval_error_str`?

If we just say that evaluating the call prevents `f(-1)` from being a constant expression, then `a` is ill-formed but `b` falls back to dynamic initialization. At runtime we skip the `if consteval` and evaluate `data[-1]`, which is undefined behavior.

This seems undesirable: this is, after all, an error that we have the opportunity to catch. This is the only such case: all other manifestly constant evaluated contexts don't have this kind of fallback to runtime. So I think it's not enough to say that constant evaluation fails, but rather that the entire program is ill-formed in this circumstance. We caught the bug at compile time, only to turn it back into a runtime bug! I want both declarations to be ill-formed.

We also have to consider the predictability question for error-handling. Here's that same example again:

::: std
```cpp
template<typename> constexpr int g(int i) {
    if (i < 0) {
        if consteval {
            std::consteval_error_str("negative-argument", "can't call g with a negative number");
        }
    }
    return 42;
}

template<typename T> int f(T(*)[g<T>(-1)]); // (1)
template<typename T> int f(T*);             // (2)
int r = f<void>(nullptr);
```
:::

If `g<T>(-1)` is called, then it'll hit the `consteval_error_str` call. But it might not be called. I think saying that if it's called, then the program is ill-formed, is probably fine. If necessary, we can further tighten the rules for substitution and actually specify one way or another (actually specify that `g` is _not_ invoked because by the time we lexically get there we know that this whole type is ill-formed, or specify that `g` _is_ invoked because we atomically substitute one type at a time), but it's probably not worth the effort.

There's a difference between these two examples. In the first, `f(-1)` is _always_ evaluated. The question is whether that happens at compile time or at runtime. In the second, `g<T>(-1)` isn't _necessarily_ evaluated. But if it is, the array bound has to be evaluated at compile time, regardless of which overload we end up selecting. Because the evaluation model is different here, I don't think of these as inconsistent decisions.

## Error-Handling in General

In a `consteval` function, calling `std::consteval_error_str` is all you'd have to do. But in a `constexpr` function that might be evaluated at runtime, you probably still want to fail.

But the question is, _how_ do you want to fail? There are so many different ways of failing:

- throw an exception (of which kind?)
- return some kind of error object (return code, `unexpected`, `false`, etc.)
- `std::abort()`
- `std::terminate()`
- etc.

That depends entirely on the circumstances. For `formatter<T>::parse`, one of my motivating examples here, we have to throw a `std::format_error` in this situation. With the formatted interface, the pattern would probably be:

::: std
```cpp
if consteval {
    std::consteval_error("bad-specifier", "Bad specifier {}", *it);
} else {
    throw std::format_error(std::format("Bad specifier {}", *it));
}
```
:::

Which can be easily handled in its own API:

::: std
```cpp
template <typename... Args>
[[noreturn]] constexpr void format_parse_failure(std::format_string<Args...> fmt, Args&&... args) {
    if consteval {
        std::consteval_error("format-parse", fmt, std::forward<Args>(args)...);
    } else {
        throw std::format_error(std::format(fmt, std::forward<Args>(args)...));
    }
}
```
:::

So we should probably provide that as well (under whichever name).

But that's a format-specific solution. But a similar pattern works just fine for other error handling mechanisms, except for wanting to return an object (unless your return object happens to have a string part - since the two cases end up being very different). I think that's okay though - at least we have the utility.

## Ordering in Diagnostics

We require that a `constexpr` object have constant destruction. To check that, the compiler can evaluate a hypothetical expression that destroys the object ([expr.const.defns]{.sref}). When should we see a message printed by that destructor?

For example:

::: std
```cpp
struct C {
    std::string_view dtor;
    constexpr C(std::string_view ctor, std::string_view dtor)
      : dtor(dtor)
    {
        std::constexpr_print_str(ctor);
    }
    constexpr ~C() {
        std::constexpr_print_str(dtor);
    }
};

auto f(int i) -> int {
    [[maybe_unused]] constexpr C c1("ctor c1", "dtor c1");
    [[maybe_unused]] constexpr C c2("ctor c2", "dtor c2");
    return i;
}

auto main() -> int {
    int x = f(1);
    int y = f(2);
    return x + y;
}
```
:::

If we think about normal C++, we would expect the output here to be:

::: std
```
ctor c1
ctor c2
dtor c2
dtor c1
ctor c1
ctor c2
dtor c2
dtor c1
```
:::

After all, we have two local variables, and we're calling the function twice, right? But those are two _runtime_ calls. At compile time, the compiler might evaluate each initializer just once and check constant destruction right after each initialization. So we might see `dtor c1` before `ctor c2`, and only four messages instead of eight. In fact, that's [exactly what happens](#implementation-experience).

I think having compile-time messaging with potentially surprising ordering when it comes to destruction is a lot more valuable than not having compile-time messaging. Besides, this question of ordering is really only relevant for printing — and that's really for debugging compile-time evaluation, so it's not a huge problem. For warnings and errors, I care much more about getting the diagnostic than about its order relative to other diagnostics.

## Errors in Constraints

Let's take another look at the [negative argument example](#predictability-of-errors), this time in a constraint:

::: std
```cpp
constexpr auto f(int i) -> int {
    if (i < 0) {
        if consteval {
            std::consteval_error_str("negative-argument", "cannot invoke f with a negative number");
        }
    }
    return i;
}

template <int I> requires (f(I) % 2 == 0)
auto g() -> void;
```
:::

Here, `g<2>()` is obviously fine and `g<3>()` doesn't satisfy the constraint. But what if we try `g<-1>()`? The rule in [temp.constr.atomic]{.sref}/3 is:

::: quote
If substitution results in an invalid type or expression in the immediate context of the atomic constraint ([temp.deduct.general]), the constraint is not satisfied. Otherwise, the lvalue-to-rvalue conversion ([conv.lval]) is performed if necessary, and `E` shall be a constant expression of type `bool`.
:::

Substituting `-1` for `I` is fine. It's _evaluating_ `f(-1)` that gets us into trouble. The result of substitution into an atomic constraint to determine whether it's satisfied is manifestly constant-evaluated ([expr.const.defns]{.sref}). Under this proposal that evaluation is [constexpr-erroneous](#constexpr-erroneous-evaluations), so the program is ill-formed. Even if we had another overload of `g` to fall back on, we'd still get a hard error.

If we want to be able to recover from the error and have the constraint evaluate to `false`, we have a different tool for that: an exception that the condition can catch.

## Warnings and Tagging

Consider the call:

::: std
```cpp
std::format("x={} and y=", x, y);
```
:::

The user probably intended to format both `x` and `y`, but actually forgot to write the `{}` for the second argument. Which means that this call has an extra argument that is not used by any of the formatters. This is, surprisingly to many people, not an error. This is by design - to handle use-cases like translation, where some of the arguments may not be used, which is an important use-case of `format`. (Note that the opposite case, not providing enough arguments, is a compile error).

However, it is not a use-case that exists in every domain. For many users of `format`, the above (not consuming every format argument) is a bug.

One approach that we could take is to allow the `format` library to flag potential misuses in a way that users can opt in to or opt out of. We even have a tool for that already: warnings! If the format library could issue a custom diagnostic, like:

::: std
```cpp
std::constexpr_warning(
  "format-too-many-args",
  "Format string consumed {} arguments but {} were provided.",
  current_arg, total);
```
:::

Then the implementation could let users opt in with `-Wformat-too-many-args` (or maybe opt out with `-Wno-format-too-many-args`, or maybe some other invocation).

Moreover, even if *some* parts of your application do translation, many others might not. Perhaps rather than globally adding `-Wno-format-too-many-args`, an implementation would allow a `#pragma` to enable (or disable) this particular warning for the duration of a translation unit. Implementations already do this sort of thing, which is exactly what we want. All we need to do is allow a library author to provide a tag.

There are probably many such examples in many libraries. Giving library authors the power to warn users (and users the power to choose their warning granularity) seems very useful.

### Tag Restrictions

During an [SG-16 telecon](https://github.com/sg16-unicode/sg16-meetings/tree/master?tab=readme-ov-file#april-10th-2024), there was some discussion on what the requirements are of the tag we want to pass to `std::constexpr_warning`. For instance, should this be a core language facility so that we can require a string literal?

Unfortunately, I don't think we can require a string literal - since that would prohibit future evolution to add the format API on top of `std::constexpr_warning_str` and friends. Such an API would need to forward its argument down to the hypothetical core language feature, at which point we lose "string-literal-ness." We should, however, strongly encourage users to only use string literal tags.

But we do have to have requirements on the tag, since this is going to be something that we want to expose externally as described above - whether as a command-line flag or `#pragma`. So no quotes, semicolons, or other characters with special meaning in command line shells.

My opening bid (and I am obviously not a text guy) is that a tag is only allowed to contain `A-Z`{.x}, `a-z`, `0-9`{.x}, `_`, `-`{.x}, and `=`{.x}. That's a pretty limited set, but it's probably sufficient for the use-case and should not cause problems on shells, etc.

### Tagging in other interfaces

[@P2758R2] only introduced a `tag` parameter for `warning` but not for `print` or `error`. SG16 suggested that each of the interfaces should accept a tag. So the tag is optional for `print` and mandatory for `warning` and `error`. A user could suppress a warning or elevate it to an error by tag. Suppressing the text of an error, on the other hand, doesn't make the program well-formed.

## Constexpr-Erroneous Evaluations

One of the things that came up during Core review is that we need a way to specify how exactly `std::consteval_error_str` induces failure. Jason Merrill suggested the notion of a _constexpr-erroneous value_. But what value does a call to a `[[noreturn]]` function produce? In this revision, it's the _evaluation_ that's constexpr-erroneous.

Consider `int b = f(-1);` from [earlier](#predictability-of-errors). If constant evaluation failed for some normal reason (typically: the values just aren't constant), we'd fall back to dynamic initialization. But all the values here _are_ constant, we _could_ read all the parameters and `f` told us it was wrong. Widening the evaluation to include the rest of `f` isn't going to magically make `-1` a valid index.

The idea is to stop the evaluation as soon as we hit the error. The evaluation of the initializer is then constexpr-erroneous, but that doesn't prevent it from being a constant expression. So `b` still has constant initialization, which makes its initializer manifestly constant-evaluated. And a manifestly constant-evaluated expression whose evaluation is constexpr-erroneous makes the program ill-formed.

There's a subtlety here. Consider:

::: std
```cpp
constexpr int f(int i, std::string_view name) {
    if consteval {
        if (i < 0) {
            std::consteval_error_str("negative-index",
                std::string(name) + " cannot be negative");
        }
    }
    return i;
}

int x = f(-1, "the starting index");
```
:::

Suppose the temporary `string` allocates memory. If we stop the evaluation at the error, we never get to the destructor. Normally, failing to deallocate that memory would prevent the initializer from being a core constant expression. We certainly don't want the length of the error message to determine whether we diagnose `x`.

This matters for the formatted interface too: `std::format` returns a `string`. So we relax the deallocation requirement for a constexpr-erroneous evaluation. We make a similar exception for the destruction of exception objects, since we might report an error from a `catch` handler.

### Immediate Escalation

In [@P2564R3], we introduced the notion of immediate escalation. That is, a call to a `consteval` function that isn't constant might lead to the function it is in getting itself turned into a `consteval` function. This is an important fix to ensure that it is actually possible to run a wide variety of code at compile time.

But the rule is overly broad right now. Consider this reduction from a bug that Jonathan Wakely and I happened to be discussing while I was working on this paper:

::: std
```cpp
#include <print>

template <typename... Args>
void echo(Args&&... args) {
    #ifdef LAMBDA
    [&]{ std::print("{}", args...); }();
    #else
    std::print("{}", args...);
    #endif
}

int main() {
    echo();
}
```
:::

Here, we're basically calling `std::print("{}")`, which is ill-formed because we're providing one replacement field but no arguments to format. The mechanism by which this happens is that `"{}"` is used to initialize an object of type `std::format_string<>`, which has a `consteval` constructor, but will fail to be a constant expression. So the intent is that this is an error right here.

However.

What this actually means is that the construction of the `std::format_string<>` is immediate-escalating. And that causes outer functions to become `consteval`, if possible. That's not what we actually want to happen here. `consteval` propagation solves the problem of widening the bubble of what is being constant-evaluated, so that more things become constant, so that constant evaluation can succeed. The typical example here is reading function parameters — they are not constant expressions, so they cause the function to become `consteval` so that they don't have to be. But in this case, we didn't fail because our expression was insufficiently constant — we failed because our expression was *wrong*!

The result of immediate-escalation here is that the compiler ends up doing more work to produce more confusing error messages. In this case, with the direct function template we still get a reasonable error:

::: std
```
<source>:8:16: error: call to consteval function 'std::basic_format_string<char>("{}")' is not a constant expression
    8 |     std::print("{}", args...);
      |                ^~~~
In file included from /opt/compiler-explorer/gcc-trunk-20250106/include/c++/15.0.0/print:43,
                 from <source>:1:
<source>:8:16:   in 'constexpr' expansion of 'std::basic_format_string<char>("{}")'
/opt/compiler-explorer/gcc-trunk-20250106/include/c++/15.0.0/format:4377:19:   in 'constexpr' expansion of '__scanner.std::__format::_Checking_scanner<char>::std::__format::_Scanner<char>.std::__format::_Scanner<char>::_M_scan()'
/opt/compiler-explorer/gcc-trunk-20250106/include/c++/15.0.0/format:4032:37:   in 'constexpr' expansion of '((std::__format::_Scanner<char>*)this)->std::__format::_Scanner<char>::_M_pc.std::__format::_Scanner<char>::_Parse_context::std::basic_format_parse_context<char>.std::basic_format_parse_context<char>::next_arg_id()'
/opt/compiler-explorer/gcc-trunk-20250106/include/c++/15.0.0/format:278:56: error: call to non-'constexpr' function 'void std::__format::__invalid_arg_id_in_format_string()'
  278 |             __format::__invalid_arg_id_in_format_string();
      |             ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~^~
/opt/compiler-explorer/gcc-trunk-20250106/include/c++/15.0.0/format:224:3: note: 'void std::__format::__invalid_arg_id_in_format_string()' declared here
  224 |   __invalid_arg_id_in_format_string()
      |   ^~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
```
:::

But wrap it in a lambda and the error ceases to make sense to most people:

::: std
```
<source>:6:38: error: call to consteval function '<lambda closure object>echo<>()::<lambda()>().echo<>()::<lambda()>()' is not a constant expression
    6 |     [&]{ std::print("{}", args...); }();
      |     ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~^~
<source>:6:38: error: 'echo<>()::<lambda()>' called in a constant expression
<source>:6:5: note: 'echo<>()::<lambda()>' is not usable as a 'constexpr' function because:
    6 |     [&]{ std::print("{}", args...); }();
      |     ^
<source>:6:20: error: call to non-'constexpr' function 'void std::print(format_string<_Args ...>, _Args&& ...) [with _Args = {}; format_string<_Args ...> = basic_format_string<char>]'
    6 |     [&]{ std::print("{}", args...); }();
      |          ~~~~~~~~~~^~~~~~~~~~~~~~~
In file included from <source>:1:
/opt/compiler-explorer/gcc-trunk-20250106/include/c++/15.0.0/print:117:5: note: 'void std::print(format_string<_Args ...>, _Args&& ...) [with _Args = {}; format_string<_Args ...> = basic_format_string<char>]' declared here
  117 |     print(format_string<_Args...> __fmt, _Args&&... __args)
      |     ^~~~~
<source>:6:21: note: 'echo<>()::<lambda()>' was promoted to an immediate function because its body contains an immediate-escalating expression 'std::basic_format_string<char>("{}")'
    6 |     [&]{ std::print("{}", args...); }();
      |                     ^~~~
```
:::

If the format string checker instead calls `std::consteval_error_str`, the construction can still be a constant expression. So it doesn't cause immediate escalation, and we get the diagnostic about the missing argument right where we wanted it.

### Exceptions

The next question is which evaluations should be constexpr-erroneous. Obviously a call to `std::consteval_error_str` — that's the point of the paper. I think in the future we'll want to tackle things like `std::abort()`, `std::terminate()`, possibly even any `[[noreturn]]` function.

But what about escaped exceptions? Consider this example:

::: std
```cpp
constexpr std::array<int, 3> data = {1, 2, 3};

int v1 = data.at(5);

void f() {
  try {
    static int v2 = data.at(6);
  } catch (...) {

  }
}

int main() {
  f();
}
```
:::

Both `v1` and `v2` have static storage duration. Neither is constant-initialized, because an exception escapes the initializer. For `v1`, that means we call `std::terminate` at runtime. For `v2`, considered separately, we catch the exception at runtime. Treating an exception escaping an initializer as constexpr-erroneous would catch the bug in `v1`, but it would _also_ turn `v2` into a compile-time error.

Now, `v2` is pretty strange code. If the index were a parameter of `f`, one call might fail and the next might succeed. With `6`, _every_ call will fail.

The problem is, a constexpr-erroneous expression isn't recoverable. But an exception, by definition, is:

::: std
```cpp
consteval void throw_up(int i) {
  if (i == 0) throw 42;
}

template <int I>
constexpr bool attempt_to() {
  try {
    throw_up(I);
    return true;
  } catch (...) {
    return false;
  }
}

static_assert(!attempt_to<0>());
static_assert(attempt_to<1>());
```
:::

Consider `throw_up(0)` on its own. The exception escapes, so the call isn't a constant expression. That makes the call immediate-escalating and `attempt_to<0>` an immediate function. But now we evaluate the whole call to `attempt_to<0>()`, which _is_ a constant expression: we catch the exception and return `false`. If we treated the exception escaping `throw_up(0)` as a constexpr-erroneous evaluation, we'd never get to the handler.

## Other Encodings

In [@P2758R4], the only overloads proposed took `string_view`s. It was suggested that there should be additional overloads taking `u8string_view`, especially in light of the fact that [@P2996R9]{.title} and [@P3560R0]{.title} both are providing facilities that yield `u8string_view`s. Those should be able to be emitted as well.

Thus starting in R5, this paper is also proposing an added set of overloads taking `u8string_view`. There was no consensus in SG16 to add further overloads (e.g. taking `wstring_view`, `u16string_view`, etc.).

## Constexpr or Consteval?

Every revision of this proposal up through R5 proposed that all of the functions be declared `constexpr`. I no longer believe that's the correct shape. Consider a `do` expression ([@P2806R6]) like this, inside a `consteval` function:

::: std
```cpp
int x = do {
    if (can_parse) {
        do return 0;
    }

    throw "failed to parse";
};
```
:::

That's a valid expression. Either we produce an `int` or we throw. But if we change it to use the R5 API:

::: std
```cpp
int x = do {
    if (can_parse) {
        do return 0;
    }

    std::constexpr_error_str("parse", "failed to parse");
};
```
:::

This is now ill-formed, because we're falling off the end of the `do` expression. Similar formulations in functions lead to warnings for the same thing. But we're _not_ falling off the end of the expression — we're failing. The way to address this is to make `constexpr_error_str` a `[[noreturn]]` function. But we can't do that and keep the R5 runtime semantics: at runtime, the function does nothing and returns. Making it `consteval` removes that problem.

Which, arguably, is the right shape anyway. 100% of my experience with this utility so far has been in `consteval` functions, so the question of "what should the runtime behavior actually be" just hasn't come up. But contexts where it _does_ come up are situations like the `format_parse_failure()` function [shown earlier](#error-handling-in-general). Where in general it sure seems like if at compile-time you want to fail, then either (1) you're in a `consteval` context anyway so that's the only case or (2) you probably want some sort of failure at runtime as well (whether that's an exception or an assertion or at least a log of some sort depends on the situation).

To that end, making the error form `consteval` seems like a strict improvement: it allows it to be `[[noreturn]]` while also forcing consideration of runtime behavior.

What about the other forms? Those definitely cannot be `[[noreturn]]`, but should `constexpr_print_str` be `constexpr` or `consteval`? If we make it `consteval` too, then `std::constexpr_print_str("hi")` is a constant expression, and that might just print on its own even when you don't want it to. You'd have to wrap it in `if consteval` — which there's not necessarily a runtime version of this that would be equivalent, since this is primarily a compile-time debugging utility. The same holds for `constexpr_warning_str`.

As such, starting in R6, this paper proposes to change the original trio (omitting the tagged `print` and `u8string_view` overloads for simplicity):

::: std
```cpp
namespace std {
  constexpr void constexpr_print_str(string_view) noexcept;
  constexpr void constexpr_warning_str($tag-string$, string_view) noexcept;
  constexpr void constexpr_error_str($tag-string$, string_view) noexcept;
}
```
:::

to this:

::: std
```cpp
namespace std {
  constexpr void constexpr_print_str(string_view) noexcept;
  constexpr void constexpr_warning_str($tag-string$, string_view) noexcept;
  [[noreturn]] consteval void consteval_error_str($tag-string$, string_view) noexcept;
}
```
:::

Should we also rename `constexpr_error_str` to `consteval_error_str`? There's value in having consistent names. But there's also value in making it obvious that one of these functions is different from the others. For now, I'm changing the name.

# Proposal

This paper proposes the following:

1. Introduce `std::constexpr_print_str(msg)` and `std::constexpr_print_str(tag, msg)` to print a message when evaluating a manifestly constant-evaluated expression or conversion, with no effect at runtime.
2. Introduce `std::consteval_error_str(tag, msg)` to stop evaluation and report an error. The enclosing evaluation is [constexpr-erroneous](#constexpr-erroneous-evaluations). If the enclosing expression or conversion is manifestly constant-evaluated, the program is ill-formed. EWG took a poll in February 2023 to encourage work on the ability to print multiple errors per constant evaluation but still result in a failed TU:

    |SF|F|N|A|SA|
    |-|-|-|-|-|
    |5|10|3|1|0|

    However, that would require two different error functions: one that stops evaluation and one that lets it continue. There's precedent for this in Catch2: `REQUIRE` stops the test immediately, while `CHECK` lets it continue so you can see further failures. But in a constant evaluation we can collect as many errors as we like into a single message. I think the `REQUIRE` functionality is critical, the `CHECK` one less so.

3. Introduce `std::constexpr_warning_str(tag, msg)` to issue a compile-time warning, with no effect at runtime. Implementations should let users suppress warnings or promote them to errors by tag.

All three facilities accept either a `string_view` or a `u8string_view` as the message. The formatted counterparts are proposed separately in [@P4364R0]{.title}.

## What Header?

This proposal is introducing a set of functions that look like this (plus another set of overloads taking `u8string_view`). What header should they go in?

::: std
```cpp
namespace std {
  constexpr void constexpr_print_str(string_view) noexcept;
  constexpr void constexpr_print_str($tag-string$, string_view) noexcept;
  constexpr void constexpr_warning_str($tag-string$, string_view) noexcept;
  [[noreturn]] consteval void consteval_error_str($tag-string$, string_view) noexcept;
}
```
:::

Earlier revisions of this paper put them in `<type_traits>`, which on the one hand makes sense (they are low-level compiler interaction facilities) and on the other hand does not (they use `string_view`, which isn't currently provided by `<type_traits>`).

There are a few other things we could do.

* Put them in `<meta>`, which already requires `string_view`. Although this isn't strictly speaking a metaprogramming facility.
* Put them in a new header `<consteval>`.
* Change the API to take either just `char const*` or `char const*` and `size_t` (relying on [@P4364R0] to provide the more user-friendly interface).
* Change the API to take a shape that is more like the `static_assert` rule: either a `char const*` or some type `M` where `M.data()` is convertible to `char const*` and `M.size()` is convertible to `size_t`. That's basically what is implemented in GCC (see below), but feels quite un-library-y.

Instead, I'm proposing we put them into `<debugging>`. Which... isn't entirely wrong. These are utilities to help catch/understand problems with your program. Just at compile time rather than runtime.

## Implementation Experience

GCC 16 provides `__builtin_constexpr_diag`, on top of which we can implement the library interface. I've also implemented the compiler support and the `<debugging>` interface in [my Clang fork](https://github.com/brevzin/llvm-project/tree/compiler-explorer/barry).

I've found both printing and reporting errors useful in practice in [@P4380R1]{.title}. For instance, when a macro generates code that doesn't compile, I can print the tokens it produced and see that I declared a parameter named `p0` but tried to use `q0`. And when I know that a macro can't produce a valid expansion, I can tell the user _why_ instead of generating bad code and hoping for a useful diagnostic.

[This program](ce:reject-zero) fails to compile as desired on both implementations. The demo uses a small wrapper around the GCC builtin and the library function on Clang. GCC 16 only accepts letters, digits, and underscores in tags, hence `reject_zero` rather than `reject-zero`.

::: std
```cpp
constexpr int foo(int a) {
  if consteval {
    if (a == 0) {
        std::consteval_error_str("reject_zero", "can't call with a == 0");
    }
  }

  return a;
}

int a = foo(2); // OK
int b = foo(0); // error: can't call with a == 0 [reject_zero]
```
:::

For the [example with two local `constexpr` objects](#ordering-in-diagnostics), [both implementations](ce:ordering) emit the same four messages, in the same order (omitting the rest of the diagnostics):

::: std
```
ctor c1
dtor c1
ctor c2
dtor c2
```
:::

I think both the number and the ordering of these messages are reasonable.


# Wording

Allow a constexpr-erroneous evaluation to end without deallocating storage or destroying exception objects in [expr.const.core]{.sref}/2:

::: {.std .wording}
[2]{.pnum} An expression `$E$` is a *core constant expression* unless the evaluation of `$E$`, following the rules of the abstract machine ([intro.execution]), would evaluate one of the following:

* [...]{.skip}
* [2.20]{.pnum} a *new-expression* ([expr.new]), unless either
  * [2.20.1]{.pnum} the selected allocation function is a replaceable global allocation function ([new.delete.single], [new.delete.array]) and [either the evaluation of `$E$` is constexpr-erroneous ([expr.const.defns]) or]{.addu} the allocated storage is deallocated within the evaluation of `$E$`, or
  * [2.20.2]{.pnum} the selected allocation function is a non-allocating form ([new.delete.placement]) [...]
* [...]{.skip}
* [2.22]{.pnum} a call to an instance of `std::allocator<T>::allocate` ([allocator.members]), unless [the evaluation of `$E$` is constexpr-erroneous or]{.addu} the allocated storage is deallocated within the evaluation of `$E$`;
* [...]{.skip}
* [2.24]{.pnum} a construction of an exception object, unless [the evaluation of `$E$` is constexpr-erroneous or]{.addu} the exception object and all of its implicit copies created by invocations of `std::current_exception` or `std::rethrow_exception` ([propagation]) are destroyed within the evaluation of `$E$`;
* [...]{.skip}
:::

Ensure that a constexpr-erroneous core constant expression is still a constant expression, so that it does not fall back to dynamic initialization, in [expr.const.const]{.sref}/4:

::: {.std .wording}
[4]{.pnum} A core constant expression is a _constant expression_ unless

* [4.1]{.pnum} it is a prvalue whose result object ([basic.lval]) has a constituent value that is an invalid pointer value ([basic.compound]) or is indeterminate or erroneous ([basic.indet])[, and]{.addu}
* [4.2]{.pnum} [its evaluation is not constexpr-erroneous ([expr.const.defns])]{.addu}.
:::

Define constexpr-erroneous in [expr.const.defns]{.sref}, after the definition of manifestly constant-evaluated:

::: {.std .wording}
[1]{.pnum} An expression or conversion is _manifestly constant-evaluated_ if it is [...]

::: addu
[#]{.pnum} Certain evaluations are specified to be _constexpr-erroneous_ ([debugging.consteval]). If a constexpr-erroneous evaluation occurs as part of the evaluation of an expression or conversion `$E$`, the evaluation of `$E$` is itself constexpr-erroneous and ends immediately. No subsequent evaluations are performed as part of the evaluation of `$E$`.

[#]{.pnum} If the evaluation of a manifestly constant-evaluated expression or conversion is constexpr-erroneous, the program is ill-formed.

[Such an expression can still be a core constant expression ([expr.const.core]) and a constant expression ([expr.const.const]). In particular, a variable whose initialization is constexpr-erroneous can still be constant-initialized ([expr.const.init]), in which case its initializer is manifestly constant-evaluated and the program is ill-formed, rather than the variable being dynamically initialized ([basic.start.static]). Similarly, a constexpr-erroneous immediate invocation can still be a constant expression, in which case it is not immediate-escalating ([expr.const.imm]).]{.note}

::: example
```cpp
constexpr int foo(int a) {
  if consteval {
    if (a == 0) {
      std::consteval_error_str("reject-zero", "can't call with a == 0");
      std::consteval_error_str("reject-zero", "second error"); // not evaluated during constant evaluation
    }
  }
  return a;
}

int g = 0;
int x = foo(2);                   // OK, constant-initialized
int y = foo(0);                   // error: initializer is manifestly constant-evaluated
                                  // and its evaluation is constexpr-erroneous
int z = foo(g);                   // OK, foo(g) is not a core constant expression; dynamic initialization

void h() {
  const int a = foo(0);           // error: initializer is manifestly constant-evaluated
                                  // and its evaluation is constexpr-erroneous
  int b = foo(0);                 // OK, initializer is not manifestly constant-evaluated
}

consteval int checked(int i) { return foo(i); }

template <class T>
constexpr int f(T t) {
  return checked(t);              // OK, checked(t) is not a constant expression, so it is
}                                 // immediate-escalating and f<int> is an immediate function

template <class T>
constexpr int k(T) {
  return checked(0);              // error: checked(0) is a constant expression, so it is not
}                                 // immediate-escalating, and its evaluation is constexpr-erroneous

int q = f(1);                     // OK
auto p = &k<int>;
```
:::
:::
:::

Amend [debugging.general]{.sref}/1:

::: {.std .wording}
[1]{.pnum} Subclause [debugging] describes functionality to [emit messages during program translation and to]{.addu} introspect and interact with the execution of the program.

[The facilities [provided by the debugging functionality]{.rm} [in [debugging.utility]]{.addu} interact with a program that could be tracing the execution of a C++ program, such as a debugger.]{.note}
:::

Add to [debugging.syn]{.sref}:

::: {.std .wording}
```diff
// all freestanding
namespace std {
  // [debugging.utility], utility
  void breakpoint() noexcept;
  void breakpoint_if_debugging() noexcept;
  bool is_debugger_present() noexcept;

+ // [debugging.consteval], emitting messages during program translation
+ struct $tag-string$; // exposition-only
+
+ constexpr void constexpr_print_str(string_view) noexcept;
+ constexpr void constexpr_print_str(u8string_view) noexcept;
+ constexpr void constexpr_print_str($tag-string$, string_view) noexcept;
+ constexpr void constexpr_print_str($tag-string$, u8string_view) noexcept;
+ constexpr void constexpr_warning_str($tag-string$, string_view) noexcept;
+ constexpr void constexpr_warning_str($tag-string$, u8string_view) noexcept;
+ [[noreturn]] consteval void consteval_error_str($tag-string$, string_view) noexcept;
+ [[noreturn]] consteval void consteval_error_str($tag-string$, u8string_view) noexcept;
}
```
:::

Add a new subclause [debugging.consteval] after [debugging.utility]{.sref} named "Emitting messages during program translation":

::: {.std .wording}
::: addu
[1]{.pnum} The facilities in this subclause are used to emit messages during program translation. The ordering and number of diagnostics emitted by the functions defined in this subclause are unspecified.

::: example
```cpp
struct C {
    string_view dtor;
    constexpr C(string_view ctor, string_view dtor) : dtor(dtor) { constexpr_print_str(ctor); }
    constexpr ~C() { constexpr_print_str(dtor); }
};

int f(int i) {
    constexpr C c1("ctor c1", "dtor c1");
    constexpr C c2("ctor c2", "dtor c2");
    return i;
}

int main() {
    int x = f(1);
    int y = f(2);
    return x + y;
}
```

A possible compile-time output of this program is:
```
ctor c1
dtor c1
ctor c2
dtor c2
```
:::

[#]{.pnum} The text of a `string_view` or `u8string_view` `$M$` is formed by the sequence of `$M$.size()` code units starting at `$M$.data()`, interpreted in the ordinary literal encoding ([lex.charset]) or UTF-8, respectively.

[#]{.pnum} It is unspecified whether, or at what point, a diagnostic message is emitted for a call evaluated in determining whether an object has constant destruction ([expr.const.defns]).

```
struct $tag-string$ { // exposition-only
private:
  string_view $str$;  // exposition-only

public:
  template<class T> consteval $tag-string$(const T& s);
};
```

```
template<class T> consteval $tag-string$(const T& s);
```

[#]{.pnum} *Constraints*: `const T&` models `convertible_to<string_view>`.

[#]{.pnum} *Effects*: Direct-non-list-initializes `$str$` with `s`.

[#]{.pnum} *Constant When*: Every character in `$str$` is either a `$nondigit$`, a `$digit$`, a `-` (U+002D HYPHEN-MINUS), or a `=` (U+003D EQUALS SIGN).


```
constexpr void constexpr_print_str(string_view msg) noexcept;
constexpr void constexpr_print_str(u8string_view msg) noexcept;
constexpr void constexpr_print_str($tag-string$ tag, string_view msg) noexcept;
constexpr void constexpr_print_str($tag-string$ tag, u8string_view msg) noexcept;
```
[#]{.pnum} *Effects*: None.

[#]{.pnum} *Recommended practice*: When a call to one of these functions is evaluated as part of the evaluation of a manifestly constant-evaluated expression or conversion ([expr.const.defns]), implementations should issue a diagnostic message that includes the text of `$tag$.$str$`, if provided, and `msg`.

```
constexpr void constexpr_warning_str($tag-string$ tag, string_view msg) noexcept;
constexpr void constexpr_warning_str($tag-string$ tag, u8string_view msg) noexcept;
```
[#]{.pnum} *Effects*: None.

[#]{.pnum} *Remarks*: It is implementation-defined whether the evaluation of a call to one of these functions during constant evaluation is constexpr-erroneous ([expr.const.defns]).

[#]{.pnum} *Recommended practice*: When a call to one of these functions is evaluated as part of the evaluation of a manifestly constant-evaluated expression or conversion, implementations should issue a warning unless the evaluation of the call is constexpr-erroneous. The warning or the diagnostic message issued for the resulting ill-formed program should include the text of `$tag$.$str$` and `msg`. Implementations should provide a mechanism allowing users to select, based on the value of `$tag$.$str$`, whether such a call results in a warning, no diagnostic, or a constexpr-erroneous evaluation.

```
[[noreturn]] consteval void consteval_error_str($tag-string$ tag, string_view msg) noexcept;
[[noreturn]] consteval void consteval_error_str($tag-string$ tag, u8string_view msg) noexcept;
```
[#]{.pnum} *Effects*: None.

[#]{.pnum} *Remarks*: The evaluation of a call to one of these functions is constexpr-erroneous ([expr.const.defns]).

[#]{.pnum} *Recommended practice*: The diagnostic message issued for the resulting ill-formed program should include the text of `$tag$.$str$` and `msg`.
:::
:::

## Feature-Test Macro

Add to [version.syn]{.sref}:

::: bq
::: addu
```
#define __cpp_lib_compile_time_messages 2027XXL // freestanding, also in <debugging>
```
:::
:::


---
references:
    - id: P2806R6
      citation-label: P2806R6
      title: "`do` expressions"
      author:
        - family: Bruno Cardoso Lopes
        - family: Zach Laine
        - family: Michael Park
        - family: Barry Revzin
      issued:
        date-parts:
        - - 2026
          - 12
          - 14
      URL: https://wg21.link/p2806r6
---
