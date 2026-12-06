---
title: "Forwarding reference to specific type/template"
document: P2481R3
date: today
audience: EWG
author:
    - name: Barry Revzin
      email: <barry.revzin@gmail.com>
    - name: Daveed Vandevoorde
      email: <daveed@edg.com>
    - name: Corentin Jabot
      email: <corentin.jabot@gmail.com>
toc: true
status: progress
---

# Revision History {- .unlisted .collapsed}

Since [@P2481R2], added Corentin and Daveed to the authors. We finally found good syntax during the Búzios meeting in November 2026! And implemented it.

When [@P2481R1] was discussed in Issaquah, polls were taken. There was weak consensus to solve the problem as a whole, but there was clear preference to see "a new forwarding reference syntax":

|SF|F|N|A|SA|
|-|-|-|-|-|
|1|7|3|0|0|

Over "additional syntax in the parameter declaration":

|SF|F|N|A|SA|
|-|-|-|-|-|
|3|2|4|1|2|

So this paper focuses on trying to find a solution that satisfies that preference.

Since [@P2481R0], added [Circle's approach](#circles-approach) and a choice implementor quote.

# Introduction

There are many situations where the goal of a function template is to deduce an arbitrary type - an arbitrary range, an arbitrary value, an arbitrary predicate, and so forth. But sometimes, we need something more specific. While we still want to allow for deducing `const` vs mutable and lvalue vs rvalue, we know either what concrete type or concrete class template we need - and simply want to deduce _just_ that. With the adoption of [@P0847R7], the incidence of this will only go up.

It may help if I provide a few examples.

## `std::tuple` converting constructor

`std::tuple<T...>` is constructible from `std::tuple<U...> $cv$ $ref$` when `T...` and `U...` are the same size and each `T` is constructible from `U $cv$ $ref$` (plus another constraint to avoid clashing with other constructors that I'm just going to ignore for the purposes of this paper). The way this would be written today is:

::: std
```cpp
template <typename... Ts>
struct tuple {
    template <typename... Us>
        requires sizeof...(Ts) == sizeof...(Us)
              && (is_constructible_v<Ts, Us&> && ...)
    tuple(tuple<Us...>&);

    template <typename... Us>
        requires sizeof...(Ts) == sizeof...(Us)
              && (is_constructible_v<Ts, Us const&> && ...)
    tuple(tuple<Us...> const&);

    template <typename... Us>
        requires sizeof...(Ts) == sizeof...(Us)
              && (is_constructible_v<Ts, Us&&> && ...)
    tuple(tuple<Us...>&&);

    template <typename... Us>
        requires sizeof...(Ts) == sizeof...(Us)
              && (is_constructible_v<Ts, Us const&&> && ...)
    tuple(tuple<Us...> const&&);
};
```
:::

This is pretty tedious to say the least. But it also has a subtle problem: these constructors are all _overloads_ - which means that if the one you'd think would be called is not viable, it is still possible for a different one to be invoked. For instance:

::: std
```cpp
void f(tuple<int&>);
auto g() -> tuple<int&&>;

void h() {
    f(g()); // ok!
}
```
:::

Here, we're trying to construct a `tuple<int&>` from an _rvalue_ `tuple<int&&>`. The desired behavior is that the `tuple<Us...>&&` is considered and then rejected (because `int&` is not constructible from `Us&&` - `int&&`). That part indeed happens. But the `tuple<Us...> const&` constructor still exists and that one ends up being fine (because `int&` is constructible from `Us const&` - which is `int&` here). That's surprising and undesirable.

But in order to avoid this, we'd need to only have a single constructor template. What we _want_ is to have _some kind_ of `tuple<Us...>` and just deduce the `$cv$ $ref$` part. But our only choice today is either the code above (tedious, yet mostly functional, despite this problem) or to go full template:

::: std
```cpp
template <typename... Ts>
struct tuple {
    template <typename Other>
        requires is_specialization_of<remove_cvref_t<Other>, tuple>
              && /* ???? */
    tuple(Other&& rhs);
};
```
:::

How do we write the rest of the constraint? We don't really have a good way of doing so. Besides, for types which inherit from `std::tuple`, this is now actually wrong - that derived type will not be a specialization of tuple, but rather inherit from one. We have to do extra work to get that part right, as we currently do in the `std::visit` specification - see [variant.visit]{.sref}/1.

## `std::get` for `std::tuple`

We run into the same thing for non-member functions, where we want to have `std::get<I>` be invocable on every kind of tuple. Which today likewise has to be written:

::: std
```cpp
template <size_t I, typename... Ts>
auto get(tuple<Ts...>&) -> Ts...[I]&;

template <size_t I, typename... Ts>
auto get(tuple<Ts...> const&) -> Ts...[I] const&;

template <size_t I, typename... Ts>
auto get(tuple<Ts...>&&) -> Ts...[I]&&;

template <size_t I, typename... Ts>
auto get(tuple<Ts...> const&&) -> Ts...[I] const&&;
```
:::

This one we could try to rewrite as a single function template, but in order to do that, we need to first coerce the type down to some kind of specialization of `tuple` - which ends up requiring a lot of the same work anyway.

## `transform` for `std::optional`

Whereas the previous two examples want to deduce to some specialization of a class template, this one wants to deduce to a specific type. One of the motivating examples from "deducing `this`" was to remove the quadruplication necessary when writing a set of overloads that want to preserve `const`-ness and value category. The adoption of [@P0798R8] gives us several such examples.

In C++20, we'd write it as:

::: std
```cpp
template <typename T>
struct optional {
    template <typename F> constexpr auto transform(F&&) &;
    template <typename F> constexpr auto transform(F&&) const&;
    template <typename F> constexpr auto transform(F&&) &&;
    template <typename F> constexpr auto transform(F&&) const&&;
};
```
:::

complete with quadruplicating the body. But with deducing this, we might consider writing it as:

::: std
```cpp
template <typename T>
struct optional {
    template <typename Self, typename F> constexpr auto transform(this Self&&, F&&);
};
```
:::

But this deduces too much! We don't want to deduce derived types (which in addition to unnecessary extra template instantiations, can also run into [shadowing issues](http://www.open-std.org/jtc1/sc22/wg21/docs/papers/2021/p0847r7.html#the-shadowing-mitigation-private-inheritance-problem)). We _just_ want to know what the `const`-ness and value category of the `optional` are. But the only solution at the moment is to C-style cast your way back down to your own type. And that's not a particularly popular solution, even amongst [standard library implementors](https://discourse.llvm.org/t/std-pmr-maturity/62200/17):

::: quote
FWIW, we’re no longer using explicit object member functions for `std::expected`; STL couldn’t stomach the necessary C-style cast without which the feature is not fit for purpose.
:::

## `view_interface` members

Similar to the above, but even more specific, are the members for `view_interface` (see [view.interface]{.sref}). Currently, we have a bunch of pairs of member functions:

::: std
```cpp
template <typename D>
class view_interface {
    constexpr D& derived() noexcept { return static_cast<D&>(*this); }
    constexpr D const& derived() const noexcept { return static_cast<D const&>(*this); }

public:
    constexpr bool empty() requires forward_range<D> {
        return ranges::begin(derived()) == ranges::end(derived());
    }
    constexpr bool empty() const requires forward_range<D const> {
        return ranges::begin(derived()) == ranges::end(derived());
    }
};
```
:::

With deducing this, we could write this as a single function template - deducing the self parameter such that it ends up being the derived type. But that's again deducing way too much, when all we want to do is know if we're a `D&` or a `D const&`. But we can't deduce just `const`-ness.

## The Goal

To be more concrete, the goal here is to be able to specify a particular type or a particular class template such that template deduction will _just_ deduce the `const`-ness and value category, while also (where relevant) performing a derived-to-base conversion. That is, I want to be able to implement a single function template for `optional<T>::transform` such that if I invoke it with an rvalue of type `D` that inherits publicly and unambiguously from `optional<int>`, the function template will be instantiated with a first parameter of `optional<int>&&` (not `D&&`).

Put differently, and focused more on the desired solution criteria, the goal is to be able to define this (to be clear, the syntax `$some-kind-of$` is just a placeholder):

::: std
```cpp
template <class T> struct Base { };
template <class T> struct Derived : Base<T> { };

void f($some-kind-of$(Base<int>) x) {
  std::println("Type of x is {}", display_string_of(type_of(^x)));
}

template <class T>
void g($some-kind-of$(Base<T>) y) {
  std::println("Type of y is {}", display_string_of(type_of(^y)));
}

int main() {
  Base<char> bc;
  Base<int> bi;
  Derived<char> dc;
  Derived<int> di;

  f(bi);                // prints: Type of x is Base<int>&
  f(di);                // prints: Type of x is Base<int>&
  f(std::move(di));     // prints: Type of x is Base<int>&&

  g(bc);                // deduces T=char, prints: Type of y is Base<char>&
  g(std::move(dc));     // deduces T=char, prints: Type of y is Base<char>&&
  g(std::as_const(di)); // deduces T=int, prints: Type of y is Base<int> const&
}
```
:::

Two important things to keep in mind here:

* `f` and `g` are both function templates
* The types of the parameters `x` and `y` are always some kind of `Base`, even if we pass in a `Derived`.

## Previous Ideas

In previous revisions of this paper, several syntaxes were proposed and rejected:

* `string auto&& x`
* `string&&& x`
* `forward string x`
* `T&& x : string` (Circle's approach, this annotation goes on the function parameter)
* `Q<string>` (deducing a qualifier alias template)

None of these felt viable. But we finally came up with something better in Búzios.

# Proposal

We propose a new way to annotate the template parameter to drive deduction, as in:

::: std
```cpp
template <typename T : std::string>
void f(T&& s);

struct Derived : std::string { };

auto check() -> void {
    std::string s = "msg";

    f("hello"s);  // #1: calls f<std::string>
    f(s);         // #2: calls f<std::string&>
    f("msg");     // #3: calls f<std::string>
    f(Derived{}); // #4: calls f<std::string>
}
```
:::

The way this works is that we perform deduction and then coerce the result down to the target type. Here, we have a forwarding reference to `std::string` — `s` is always some kind of `string`. For the simple calls, `#1` and `#2`, this behaves just like a regular forwarding reference. But for `#3` and `#4`, conversions are allowed to happen too. The originally deduced type is never observable — `f` never sees `char const[4]` or `Derived`.

That is the most basic example — but once we establish this kind of type coercion effect during the deduction process, it gives us a way to provide very clean solutions to all of our earlier examples.

Note that this is similar to the feature [in Circle](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2022/p2481r1.html#circles-approach), except we're annotating the template parameter instead of the function parameter.

## `transform` for `std::optional`

::: std
```cpp
template <typename T>
struct optional {
    template <typename Self : optional, typename F>
    constexpr auto transform(this Self&&, F&&);
};
```
:::

The issue with using deducing this for implementing things like `optional<T>::transform` (and the many similar overload sets in `optional` and `expected`) is that we deduce too much, including potentially derived types. This problem was discussed in [@P0847R7] [here](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2021/p0847r7.html#the-shadowing-mitigation-private-inheritance-problem), and can these days be mitigated by doing a base-class splice with reflection to avoid having to do the prior C-style cast mitigation.

But even there, we're writing a bunch of ugly syntax to solve a problem introduced by unnecessarily deducing derived types. The above formulation simply never deduces `Self` as anything other than `optional` (possibly `const`, possibly lvalue reference). Using the concrete example from [@P0847R7], this is [easily resolved](https://compiler-explorer.com/z/3WMovc9dn):

::: cmptable
### Original (Broken)
```cpp
#include <utility>

class B {
    int i;
public:
    template <typename Self>
    auto&& get(this Self&& self) {
        // we need to mitigate against shadowing
        // hence self.B::i instead of just self.i
        return std::forward<Self>(self).B::i;
    }
};

class D : private B {
    double i;
public:
    auto f() -> int {
        // error: cannot cast D to its private
        // base class B
        std::same_as<int> auto i = get();
        return i;
    }
};
```

### Proposed (Fixed)
```cpp
class B {
    int i;
public:
    template <typename Self : B>
    auto&& get(this Self&& self) {
        // no shadowing avoidance is necessary
        // self is always some kind of B
        return std::forward<Self>(self).i;
    }
};

class D : private B {
    double i;
public:
    auto f() -> int {
        std::same_as<int> auto i = get(); // OK
        return i;
    }
};
```
:::

## `std::get` and converting constructors for `std::tuple`

These are more interesting examples, since instead of coercing to a concrete type, we're coercing to a deduced template. We're at the same time deducing our `Ts...` and also deducing the cv-ref-qualifiers. Now, in the same way that the status quo implementation allows derived-to-base conversions in this form, the proposal also allows being called with an argument that inherits from, say, `std::tuple<int, double>`, but _not_ one that has a conversion function to `std::tuple<int, double>`. That follows from the form of the coercion target.

You can see both in action [here](https://compiler-explorer.com/z/fjb3P7r1n). Note also in the implementation that `std::tuple<int&>` is constructible from an rvalue `std::tuple<int&&>` (as described earlier), but `my::Tuple<int&>` is _not_ constructible from an rvalue `my::Tuple<int&&>`.

::: cmptable
### Status Quo
```cpp
template <size_t I, typename... Ts>
auto get(tuple<Ts...>& elems) -> Ts...[I]&;

template <size_t I, typename... Ts>
auto get(tuple<Ts...> const& elems) -> Ts...[I] const&;

template <size_t I, typename... Ts>
auto get(tuple<Ts...>&& elems) -> Ts...[I]&&;

template <size_t I, typename... Ts>
auto get(tuple<Ts...> const&& elems) -> Ts...[I] const&&;
```

### Proposed
```cpp
template <size_t I,
          typename... Ts,
          typename Tuple : tuple<Ts...>>
auto get(Tuple&& elems)
    -> copy_cvref_t<Tuple&&, Ts...[I]>;
```
---

```cpp
template <typename... Ts>
struct tuple {
    template <typename... Us>
        requires sizeof...(Ts) == sizeof...(Us)
              && (is_constructible_v<Ts, Us&> && ...)
    tuple(tuple<Us...>&);

    template <typename... Us>
        requires sizeof...(Ts) == sizeof...(Us)
              && (is_constructible_v<Ts, Us const&> && ...)
    tuple(tuple<Us...> const&);

    template <typename... Us>
        requires sizeof...(Ts) == sizeof...(Us)
              && (is_constructible_v<Ts, Us&&> && ...)
    tuple(tuple<Us...>&&);

    template <typename... Us>
        requires sizeof...(Ts) == sizeof...(Us)
              && (is_constructible_v<Ts, Us const&&> && ...)
    tuple(tuple<Us...> const&&);
};
```

```cpp
template <typename... Ts>
struct tuple {
    template <typename... Us,
              typename OtherTuple : tuple<Us...>>
        requires sizeof...(Ts) == sizeof...(Us)
            and (is_constructible_v<
                    Ts,
                    copy_cvref_t<OtherTuple&&, Us>
                > and ...)
    tuple(OtherTuple&& );
};
```
:::

## Homogeneous Packs

[@P1219R3]{.title} proposes syntax for homogeneous packs, both deduced and fixed. Interestingly enough, the type coercion we're proposing in this paper is sufficient to cover that problem as well:

::: cmptable
### P1219
```cpp
template <class T>
void f(T... v);
```

### This Paper
```cpp
template <class T, class... Ts : T>
void f(Ts... v);
```

---
```cpp
void f(int... v);
```

```cpp
template <class... Ts : int>
void f(Ts... v);
```
:::

A [simple example](https://compiler-explorer.com/z/Wcd9aM1fc):

::: std
```cpp
template <class... Ts : int>
constexpr auto sum(Ts... v) -> int {
    return (v + ... + 0);
}

static_assert(sum(1, 2, 3) == 6);   // OK
static_assert(sum(1, 2.5, 3) == 6); // OK, 2.5 is converted to int on the way in

template <class T, class... Ts : T>
constexpr auto sum_homogeneous(Ts... v) -> T {
    return (v + ...);
}

static_assert(sum_homogeneous(1, 2, 3) == 6);   // OK
static_assert(sum_homogeneous(1, 2.5, 3) == 6); // error: not homogeneous
```
:::

We could still introduce the syntax in the bottom-left as shorthand for the bottom-right if we want. One of the issues brought up during discussion in Búzios of [@P1219R3] was precisely this lack of long-form syntax, which this paper provides.

## Coercing/Guiding Template Deduction

One interesting problem is how to write a function template that accepts any const span. You could write this:

::: std
```cpp
template <class T>
auto f(std::span<T const> elems) -> void;
```
:::

But that function template is nearly useless, as not only can it not be called with a `std::vector<int>` or a `std::string`, it can't even be called with a `std::span<int>`. However, this proposal allows for a [way to write this](https://compiler-explorer.com/z/6zPjnq1PG):

::: std
```cpp
template <class R : std::span<std::ranges::range_value_t<R> const>>
auto f(R elems) -> void;
```
:::

Here, the call `f(std::vector{1, 2, 3})` initially deduces `R = std::vector<int>`, then it is coerced to `std::span<int const>` and that's the result of deduction. The resulting call still works. So here, `R` is always some specialization of `std::span` whose element is `const`, and taking by value is what we'd want. It can be invoked with a `vector` or `string` or any other contiguous/sized range, without extra instantiations.

## Implementation Experience

This is implemented in Barry's clang fork and is available on compiler explorer.

# Wording

::: ednote
The wording calls the type after the `:` the *bound* of the template parameter. A template argument for a bounded type template parameter is always (possibly *cvref*) bound. Template argument deduction from a function call gets there in one of two ways. If the bound itself has template parameters left to deduce (as in `typename Tuple : tuple<Ts...>`), it is deduced exactly as a function parameter of that type would be, so only the bound or a class derived from it is accepted. Otherwise, any argument that converts to the bound is accepted (as in `typename T : std::string`). This mirrors the existing rule that conversions are only considered for function parameters that don't participate in deduction ([temp.deduct.general]{.sref}/5, [@CWG1391]).
:::

## [basic.scope.pdecl]

Change [basic.scope.pdecl]{.sref}/12 so that a bounded template parameter can be named in its own bound, but not in its default template argument:

::: {.std .wording}
[12]{.pnum} The locus of a `$template-parameter$` is immediately after it[, except that the locus of a `$type-parameter$` that has a `$type-parameter-bound$` ([temp.param]) is immediately before its `$type-parameter-bound$`. Unqualified name lookup ([basic.lookup.unqual]) for a name in the default template argument of such a `$type-parameter$` does not find the template parameter it declares]{.addu}.

::: example
```diff
  typedef unsigned char T;
  template<class T
    = T               // lookup finds the typedef-name
    , T               // lookup finds the template parameter
      N = 0> struct A { };
+
+ typedef std::span<const int> R;
+ template<class R : std::span<const std::ranges::range_value_t<R>>  // lookup finds the template parameter
+   = R>              // lookup finds the typedef-name
+   void f(R);
```
:::
:::

## [temp.param]

Extend the grammar for `$type-parameter$` in [temp.param]{.sref}/1:

::: {.std .wording}
```diff
  $type-parameter$:
-   $type-parameter-key$ ...@~opt~@ $identifier$@~opt~@
-   $type-parameter-key$ $identifier$@~opt~@ = $type-id$
-   $type-constraint$ ...@~opt~@ $identifier$@~opt~@
-   $type-constraint$ $identifier$@~opt~@ = $type-id$
+   $type-parameter-key$ ...@~opt~@ $identifier$@~opt~@ $type-parameter-bound$@~opt~@
+   $type-parameter-key$ $identifier$@~opt~@ $type-parameter-bound$@~opt~@ = $type-id$
+   $type-constraint$ ...@~opt~@ $identifier$@~opt~@ $type-parameter-bound$@~opt~@
+   $type-constraint$ $identifier$@~opt~@ $type-parameter-bound$@~opt~@ = $type-id$

+ $type-parameter-bound$:
+   : $type-id$
```
:::

Add new paragraphs after [temp.param]{.sref}/10:

::: {.std .wording}
[10]{.pnum} A `$type-parameter$` that starts with a `$type-constraint$` introduces the immediately-declared constraint of the `$type-constraint$` for the parameter.

::: example
```cpp
// ...
```
:::

::: addu
[a]{.pnum} A `$type-parameter$` with a `$type-parameter-bound$` declares a *bounded* type template parameter. The type denoted by the `$type-id$` of the `$type-parameter-bound$` is the *bound* of that template parameter. The bound shall be a cv-unqualified object type. If the template parameter appears in its own bound, each such appearance shall be in a non-deduced context ([temp.deduct.type]). If a bounded type template parameter is a template parameter pack `P`, `P` may appear unexpanded in its bound. The bound of each element of `P` is then obtained by substituting that element for `P`. The bound shall not otherwise contain an unexpanded pack.

[b]{.pnum} For a type `D` and a bound `U`, the type *`D` rebased onto `U`* is determined as follows:

* [b.1]{.pnum} If `D` is "`$cv$ C`", "lvalue reference to `$cv$ C`", or "rvalue reference to `$cv$ C`", where `C` is `U` or a class derived ([class.derived]) from `U`, then `D` rebased onto `U` is "`$cv$ U`", "lvalue reference to `$cv$ U`", or "rvalue reference to `$cv$ U`", respectively.
* [b.2]{.pnum} Otherwise, it is `U`.

[Whether `U` is an accessible and unambiguous base class of `C` is not considered here. That is checked when the corresponding function parameter is initialized.]{.note}

::: example
```cpp
struct B { };
struct D : B { };

template<class T : B> void f(T&&);                  // OK
template<class T : const B> void g(T);              // error: bound is cv-qualified
template<class T : B&> void h(T);                   // error: bound is a reference type
template<class T : std::vector<T>> void i(T);       // error: T appears in a deduced context of its own bound
template<class R : std::span<const std::ranges::range_value_t<R>>>
  void j(R);                                        // OK, R appears only in a non-deduced context
template<class... Ts : int> void k(Ts...);          // OK, the bound of each element of Ts is int
template<class... Ts> struct X {
  template<class U : Ts> void m();                  // error: bound contains the unexpanded pack Ts
};
```

`D&` rebased onto `B` is `B&`, `const D` rebased onto `B` is `const B`, and `const char*` rebased onto `std::string` is `std::string`.
:::
:::

[11]{.pnum} A constant template parameter shall have one of the following (possibly cv-qualified) types:  [...]
:::

Extend [temp.param]{.sref}/19 so that template parameters deduced through a bound count as deducible:

::: {.std .wording}
[19]{.pnum} [...] If a `$template-parameter$` of a function template declares a template parameter pack, it shall not be followed by another `$template-parameter$` unless that template parameter is deducible from the parameter-type-list ([dcl.fct]) of the function template or has a default argument ([temp.deduct]). A template parameter of a deduction guide template ([temp.deduct.guide]) that does not have a default argument shall be deducible from the parameter-type-list of the deduction guide template. [For the purposes of this paragraph, a template parameter that appears in a deduced context ([temp.deduct.type]) of the bound of a type template parameter that is deducible from the parameter-type-list is also deducible from the parameter-type-list.]{.addu}
:::

## [temp.arg.type]

Add a new paragraph after [temp.arg.type]{.sref}/1:

::: {.std .wording}
[1]{.pnum} A `$template-argument$` for a type template parameter shall be a `$type-id$`.

::: example
```cpp
template <class T> class X { };
template <class T> void f(T t) { }
struct { } unnamed_obj;

void f() {
  struct A { };
  enum { e1 };
  typedef struct { } B;
  B b;
  X<A> x1;          // OK
  X<A*> x2;         // OK
  X<B> x3;          // OK
  f(e1);            // OK
  f(unnamed_obj);   // OK
  f(b);             // OK
}
```
:::

::: addu
[2]{.pnum} If the template parameter `T` is bounded ([temp.param]), let `U` be its bound after substituting the template arguments for the preceding template parameters and, if `T` appears in its own bound, the template argument for `T`. If `T` is a template parameter pack, each element of the template argument pack is checked separately, as the template argument for the corresponding element of `T`. The `$template-argument$` matches `T` only if this substitution succeeds and removing any reference and then any top-level cv-qualifiers from the template argument gives `U`.

::: example
```cpp
struct B { };
struct D : B { };

template<class T : B> struct S { };
S<B> s1;            // OK
S<const B&> s2;     // OK
S<D> s3;            // error: D is not B

template<class T : B> void f(T&&);
void g(D d) {
  f<B&>(d);         // OK, calls f<B&>(B&)
  f<D&>(d);         // error: D& does not match the template parameter T
}
```
:::
:::
:::

## [temp.over.link]

Bounds are part of the template head, so they must match in redeclarations. Change [temp.over.link]{.sref}/6:

::: {.std .wording}
[6]{.pnum} Two `$template-head$`s are *equivalent* if their `$template-parameter-list$`s have the same length, corresponding `$template-parameter$`s are equivalent and are both declared with `$type-constraint$`s that are equivalent if either `$template-parameter$` is declared with a `$type-constraint$`, [corresponding `$template-parameter$`s are both declared with `$type-parameter-bound$`s whose bounds are equivalent if either `$template-parameter$` is declared with a `$type-parameter-bound$`,]{.addu} and if either `$template-head$` has a `$requires-clause$`, they both have `$requires-clause$`s and the corresponding `$constraint-expression$`s are equivalent. [...]
:::

## [temp.func.order]

A bounded template wins a tie against an otherwise equivalent unbounded one, checked before constraints. Change [temp.func.order]{.sref}/8:

::: {.std .wording}
[8]{.pnum} If deduction against the other template succeeds for both transformed templates, constraints can be considered as follows:

* [8.1]{.pnum} If their `$template-parameter-list$`s (possibly including `$template-parameter$`s invented for an abbreviated function template ([dcl.fct])) or function parameter lists differ in length, neither template is more specialized than the other.
* [8.2]{.pnum} Otherwise: [...]
* [8.3]{.pnum} Otherwise, if the context in which the partial ordering is done is that of a call to a conversion function and the return types of the templates are not the same, then neither template is more specialized than the other.
* [8.a]{.pnum} [Otherwise, if any two corresponding template parameters both have bounds ([temp.param]) and those bounds are not equivalent, neither template is more specialized than the other.]{.addu}
* [8.b]{.pnum} [Otherwise, if one template has a bounded template parameter whose corresponding template parameter in the other template is not bounded, then: if the other template also has such a template parameter, neither template is more specialized than the other; otherwise, the first template is more specialized than the other.]{.addu}
* [8.4]{.pnum} Otherwise, if one template is more constrained than the other ([temp.constr.order]), the more constrained template is more specialized than the other.
* [8.5]{.pnum} Otherwise, neither template is more specialized than the other.

::: example
[...]
:::

::: {.example .addu}
```cpp
struct B { };
struct D : B { };

template<class T> constexpr int f(T&&) { return 0; }
template<class T : B> constexpr int f(T&&) { return 1; }

static_assert(f(B()) == 1);     // both deduce T as B; the bounded template is more specialized
static_assert(f(D()) == 0);     // binding D&& to D&& is better than binding B&& to D
```
:::
:::

## [temp.deduct.general]

Change [temp.deduct.general]{.sref}/5:

::: {.std .wording}
[5]{.pnum} The resulting substituted and adjusted function type is used as the type of the function template for template argument deduction. If a template argument has not been deduced and its corresponding template parameter has a default argument, the template argument is determined by substituting the template arguments determined for preceding template parameters into the default argument. If the substitution results in an invalid type, as described above, [or the resulting template argument does not match its template parameter ([temp.arg]),]{.addu} type deduction fails.

::: addu
A bound `U` of a type template parameter ([temp.param]) is *deducible* if, after substituting the explicitly-specified template arguments, `U` contains a template parameter that appears in a deduced context ([temp.deduct.type]).

If a template argument `D` has been deduced for a bounded type template parameter `T`, it is adjusted before the template arguments for later template parameters are determined. Let `U` be the bound of `T` after substituting the template arguments determined for preceding template parameters and `D` for `T`. If this substitution results in an invalid type, type deduction fails. Otherwise, if the bound of `T` is deducible and removing any reference and then any top-level cv-qualifiers from `D` gives neither `U` nor a class derived from `U`, type deduction fails. Otherwise, the template argument for `T` becomes `D` rebased onto `U` ([temp.param]). If `T` is a template parameter pack, each element of the deduced template argument pack is adjusted this way, as the template argument for the corresponding element of `T`.

::: example
```cpp
template<class T = int, class... Ts : std::type_identity_t<T>>
  void pick(Ts...);
pick(1, 2.5, 'c');      // calls pick<int, int, int, int>

template<class R : std::span<const std::ranges::range_value_t<R>>>
  void j(R);
std::vector<int> v;
j(v);                   // calls j<std::span<const int>>
j(42);                  // error: substituting int into the bound of R fails
```
:::
:::

When all template arguments have been deduced or obtained from default template arguments, all uses of template parameters in the template parameter list of the template are replaced with the corresponding deduced or default argument values. [...]
:::

## [temp.deduct.call]

Change [temp.deduct.call]{.sref}/1:

::: {.std .wording}
[1]{.pnum} [...] In the `P′[N]` case, if `N` is a constant template parameter, `N` is deduced from the length of the initializer list. Otherwise, [except as specified below for bounded type template parameters,]{.addu} an initializer list argument causes the parameter to be considered a non-deduced context ([temp.deduct.type]).
:::

Add a new paragraph after [temp.deduct.call]{.sref}/3:

::: {.std .wording}
[3]{.pnum} If `P` is a cv-qualified type, the top-level cv-qualifiers of `P`'s type are ignored for type deduction. If `P` is a reference type, the type referred to by `P` is used for type deduction. [...]

::: addu
[x]{.pnum} If `P`, after the adjustments above, is a bounded type template parameter `T` ([temp.param]), or names an element of a bounded type template parameter pack `T`, let `U` be the bound of `T` (or of that element) after substituting the explicitly-specified template arguments. Then:

* [x.1]{.pnum} If `U` is deducible ([temp.deduct.general]), template arguments are also deduced as described in this subclause using `U` as the function parameter type and, as the argument type, `A` as transformed above with any reference and then any top-level cv-qualifiers removed. `T` itself is deduced from `A` as usual.
* [x.2]{.pnum} Otherwise, if `U` is not dependent:
  * [x.2.1]{.pnum} if the argument is an initializer list, `U` is used in place of `A` and the initializer list rules in [temp.deduct.call]/1 do not apply;
  * [x.2.2]{.pnum} otherwise, `A` rebased onto `U` ([temp.param]) is used in place of `A`.

For such a `P`, the deduced `A` in [temp.deduct.call]/4 is formed from the template argument for `T` before it is rebased onto its bound ([temp.deduct.general]).

::: example
```cpp
struct B { };
struct D : B { };
struct X { };
D d;

template<class T : B> void f(T&&);
f(d);                     // calls f<B&>(B&)
f(D());                   // calls f<B>(B&&)
f(std::as_const(d));      // calls f<const B&>(const B&)
f(X());                   // error: calls f<B>(B&&), but X cannot be converted to B

template<class T : B> void g(T);
g(d);                     // calls g<B>(B), slicing d

template<class T : std::string> void h(T&&);
h("hello");               // calls h<std::string>(std::string&&)
h({'h', 'i'});            // calls h<std::string>(std::string&&)

template<class... Ts> struct tuple { };
struct DT : tuple<int, char> { };
struct C { operator tuple<int>() const; };

template<class... Us, class Tuple : tuple<Us...>> void m(Tuple&&);
m(DT());                  // calls m<int, char, tuple<int, char>>(tuple<int, char>&&)
m(C());                   // error: cannot deduce Us; conversion functions are not considered

template<class T, class... Ts : T> T sum(Ts...);
sum(1, 2, 3);             // calls sum<int, int, int, int>
sum(1, 2.5);              // error: T deduced as both int and double
sum<double>(1, 2.5);      // calls sum<double, double, double>
```
:::
:::

[4]{.pnum} In general, the deduction process attempts to find template argument values that will make the deduced A identical to A (after the type A is transformed as described above).
However, there are three cases that allow a difference: [...]
:::

## [temp.deduct.partial]

Add a new paragraph after [temp.deduct.partial]{.sref}/4:

::: {.std .wording}
[4]{.pnum} Each type nominated above from the parameter template and the corresponding type from the argument template are used as the types of P and A.

::: addu
[*]{.pnum} Bounds of template parameters ([temp.param]) are not considered during this deduction. [Bounds are considered later, in [temp.func.order].]{.note}
:::

[5]{.pnum} Before the partial ordering is done, certain transformations are performed on the types used for partial ordering: [...]
:::

## [cpp.predefined]

Add to the table in [cpp.predefined]{.sref}:

::: {.std .wording}
```diff
  __cpp_template_parameters        202502L
+ __cpp_template_parameter_bounds  20XXXXL
  __cpp_template_template_args     201611L
```
:::