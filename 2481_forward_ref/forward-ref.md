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

But that function template is nearly useless, as not only can it not be called with a `std::vector<int>` or a `std::string`, it can't even be called with a `std::span<int>`. However, this proposal allows for a [way to write this](ce:edges):

::: std
```cpp
template <class R : std::span<std::ranges::range_value_t<R> const>>
auto f(R elems) -> void;
```
:::

There are two quite different things we want here. We want to look at the argument as if we took it by forwarding reference, but we want to take the resulting `span` by value. Consider:

::: std
```cpp
std::vector<int> v = {1, 2, 3};
int const a[] = {4, 5};

f(v);
f(std::move(v));
f(a);
```
:::

If we just deduced `R` by value and then substituted it into its own bound, the first two calls would work but the third wouldn't. We'd deduce `int const*`, which isn't a range! We could change the parameter to `R&&`, but then we'd get different instantiations for an lvalue and an rvalue `span<int const>`. We don't want that either.

Instead, within its own bound, `R` names what we would have deduced for an invented `X` had the parameter been `X&&`. We call this the *source type*. For the three calls above, that's `vector<int>&`, `vector<int>`, and `int const(&)[2]`, respectively. In all three cases the bound works out to `span<int const>`. And now we're just taking that `span` by value. One specialization.

We do this independently for each argument, so we can also write:

::: std
```cpp
template <class R : std::span<std::ranges::range_value_t<R> const>>
auto both(R lhs, R rhs) -> void;

both(v, a);             // OK, both give us span<int const>
both(v, "hello");       // error: span<int const> vs span<char const>
```
:::

It's the results of coercion that have to agree, not the source types. And we can actually use the value category of the argument to choose the bound:

::: std
```cpp
template <class S : std::conditional_t<std::is_lvalue_reference_v<S>,
                                       std::string_view, std::string>>
auto text(S s) -> void;

std::string str;
text(str);              // takes a string_view by value
text(std::move(str));   // takes a string by value
```
:::

None of this changes how we deduce _other_ template parameters from a bound. In the homogeneous pack example above, we're still deducing `T` by value from each argument, so an `int` lvalue and an `int` rvalue agree.

## Partial Ordering

A bounded template parameter is always its bound (possibly cvref-qualified), so for partial ordering we treat it as its bound. `T&&` with `T : B` is ordered as `B&&`, and `Rhs&&` with `Rhs : tuple<Us...>` is ordered exactly as `tuple<Us...>&&` is today.

That matters for `std::tuple`. Since C++23, it also has a constructor from any `tuple-like` type, and that constraint doesn't exclude other `tuple`s:

::: std
```cpp
template <class... Ts>
struct tuple {
    // converting constructor, replacing the four overloads
    template <class... Us, class Rhs : tuple<Us...>> requires /* ... */
    tuple(Rhs&&);

    template <$tuple-like$ UTuple> requires /* ... */
    tuple(UTuple&&);
};

tuple<long> t = tuple<int>(1);
```
:::

Both constructors are viable with identical conversions. Today, `tuple(tuple<Us...>&&)` is more specialized than `tuple(UTuple&&)`, so it wins. If partial ordering ignored the bound, `Rhs&&` and `UTuple&&` would each deduce from the other, and the call would be ambiguous. Ordering `Rhs&&` as `tuple<Us...>&&` gives the same answer as today. It also means that a bounded template is more specialized than an unbounded one, whether or not the unbounded one is constrained.

Bounds that can't be replaced this way (a pack's bound, or a bound that names its own parameter) are compared alongside constraints instead. A template is more specialized than another if it is at least as bounded and at least as constrained, and either strictly more bounded or more constrained.

## The Rules, By Example

Here are the edges of the rules, one at a time ([checked here](ce:edges)). They all use:

::: std
```cpp
struct B { };
struct D : B { };
struct X { };
D d;
```
:::

**`T` is always some `B`, never a `D`:**

::: std
```cpp
template <class T : B> void f(T&&);

f(d);                 // T = B&
f(std::as_const(d));  // T = B const&
f(D());               // T = B
f(X());               // error: T = B, but X doesn't convert to B
```
:::

**When the bound has nothing to deduce, anything that converts to it works:**

::: std
```cpp
template <class T : std::string> void g(T&&);

g("hi");          // T = std::string, "hi" is converted at the call
g({'h', 'i'});    // T = std::string, the braced-init-list initializes the bound
g(42);            // error: int doesn't convert to std::string
```
:::

**By value or by `const&`, the cv-qualifiers and value category come from the parameter:**

::: std
```cpp
template <class T : B> void by_value(T);
template <class T : B> void by_cref(T const&);

by_value(d);   // T = B (sliced, but only one instantiation)
by_cref(d);    // T = B
```
:::

**When the bound has something to deduce, derived classes work, but conversions don't:**

::: std
```cpp
template <class... Ts> struct tuple { };
struct DT : tuple<int, char> { };
struct C { operator tuple<int>() const; };

template <class... Us, class Tuple : tuple<Us...>> void h(Tuple&&);

h(DT());   // Us = int, char, and Tuple = tuple<int, char>
h(C());    // error: can't deduce Us, conversion functions aren't considered
```
:::

This is the same rule that already applies to function parameters: a parameter whose type has template parameters to deduce doesn't consider conversions, and one whose type doesn't, does. `h` behaves just like `template <class... Us> void h(tuple<Us...>&&)` does today.

**Explicit template arguments have to be some `B`, and can make conversions possible again:**

::: std
```cpp
template <class T : B> void f(T&&);
f<B&>(d);   // OK
f<D&>(d);   // error: D& isn't some B

template <class T, class... Ts : T> T sum(Ts...);

sum(1, 2, 3);          // T = int
sum(1, 2.5);           // error: T is deduced as both int and double
sum<double>(1, 2.5);   // OK, the bound has nothing left to deduce, so 1 converts to double
```
:::

**A pack's bound applies to each element:**

::: std
```cpp
template <class... Ts : int> int add(Ts...);

add(1, 2.5, 3);   // Ts = int, int, int
```
:::

**A parameter can name itself in its bound, where it means what a forwarding reference would deduce:**

::: std
```cpp
template <class R : std::span<std::ranges::range_value_t<R> const>>
void view(R);

view(std::vector<int>());   // R = std::span<int const>
view(std::string());        // R = std::span<char const>
view("hello");              // source is char const(&)[6], R = std::span<char const>
view(42);                   // error: range_value_t<int> isn't valid
```
:::

It can only appear in a non-deduced context, so `template <class T : std::vector<T>>` is ill-formed.

**Class templates and default template arguments don't convert:**

::: std
```cpp
template <class T : B> struct S { };
S<B const&> s1;   // OK
S<D> s2;          // error: D isn't some B

template <class T : int = long> void dflt();
dflt();           // error: long isn't some int
```
:::

**Only a parameter that is `T` itself (up to cv- and ref-qualifiers) converts:**

::: std
```cpp
template <class T : B> void ptr(T*);
ptr(&d);   // error: T would be B, but B* isn't D*

template <class T> struct box { };
template <class... Us, class Tuple : tuple<Us...>> void boxed(box<Tuple>);
boxed(box<tuple<int, char>>());   // Us = int, char
```
:::

**Outside of calls, the bound must match exactly, but is still deduced through:**

::: std
```cpp
template <class... Us, class Tuple : tuple<Us...>> void m(Tuple&&);
void (*p1)(tuple<int, char>&&) = &m;   // Us = int, char
void (*p2)(DT&&) = &m;                 // error: DT isn't tuple<Us...>

template <class T : B> void k(T);
void (*p3)(B) = &k;   // OK
void (*p4)(D) = &k;   // error: D isn't some B
```
:::

That's the same as the four overloads would give.

**For partial ordering, a bounded parameter is ordered as its bound:**

::: std
```cpp
template <class T>     void po(T&&);   // #1
template <class T : B> void po(T&&);   // #2

po(B());   // #2, the conversions are the same, and po(B&&) is more specialized
po(D());   // #1, binding D&& directly beats converting to B&&

template <std::ranges::range R>  void print(R&&);   // #3
template <class S : std::string> void print(S&&);   // #4

std::string s;
print(s);   // #4, just as a non-template print(std::string&) would be
```
:::

**Bounds that can't be replaced that way are weighed against constraints:**

::: std
```cpp
template <class T> concept Any = true;

template <class... Ts>       void pk(Ts...);   // #5
template <class... Ts : int> void pk(Ts...);   // #6
pk(1, 2);   // #6, it's more bounded and just as constrained

template <Any... Ts>         void q(Ts...);    // #7
template <class... Ts : int> void q(Ts...);    // #8
q(1, 2);    // error: ambiguous, #7 is more constrained and #8 is more bounded
```
:::

**Partial specializations don't convert either:**

::: std
```cpp
template <class T>     struct trait     { static constexpr int value = 0; };
template <class T : B> struct trait<T*> { static constexpr int value = 1; };

static_assert(trait<B*>::value == 1);
static_assert(trait<D*>::value == 0);   // T = D doesn't match B, so the primary is used
```
:::

## Implementation Experience

This is implemented in Barry's clang fork and is available on compiler explorer.

# Wording

::: ednote
The wording calls the type after the `:` the *bound* of the template parameter. Every template argument for a bounded type template parameter is the bound, possibly cv-qualified, or a reference to such a type.

Deduction from a function call handles two cases. If the bound has template parameters of its own left to deduce (as in `typename Tuple : tuple<Ts...>`), those are deduced from the argument as if the bound were the function parameter type, so the argument has to be the bound or a class derived from it. Otherwise (as in `typename T : std::string`), deduction uses the bound in place of the argument's type, and overload resolution decides whether the argument can be converted. This mirrors [temp.arg.explicit]{.sref}/7: implicit conversions are only considered for a function parameter whose type contains no template parameters that participate in deduction.

In all other contexts (taking the address of a function template, matching a partial specialization, and so on), a deduced template argument has to match its bound as is. The bound's own template parameters are still deduced from it, so `void (*p)(tuple<int, char>&&) = &m;` deduces `Us` as `int, char`, just as it would with the four overloads.

For partial ordering, a bounded template parameter is treated as its bound. `Rhs&&` with `Rhs : tuple<Us...>` orders like `tuple<Us...>&&` does today, so it is more specialized than an unconstrained or constrained `T&&`. That includes the `tuple-like` constructor of `std::tuple`, which would otherwise make the converting constructors ambiguous.
:::

## [basic.scope.pdecl]

Change [basic.scope.pdecl]{.sref}/12 so that a bounded template parameter can be named in its own bound. [basic.lookup.general] keeps it out of its default template argument, so `template <class T : B = T>` behaves like `template <class T = T>`:

::: {.std .wording}
[12]{.pnum} The locus of a `$template-parameter$` is immediately after it[, except that the locus of a `$type-parameter$` that has a `$type-parameter-bound$` ([temp.param]) is immediately before its `$type-parameter-bound$`]{.addu}.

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
+   struct S;
```
:::
:::

## [basic.lookup.general]

Change [basic.lookup.general]{.sref}/2:

::: {.std .wording}
[2]{.pnum} There is a *program point* before the first token of the translation unit, at least one between every pair of adjacent tokens, and at least one after the last token of the translation unit.

A program point $P$ is said to *follow* any declaration in the same translation unit whose locus ([basic.scope.pdecl]) is before $P$[, except that a program point within the default template argument of a `$type-parameter$` that has a `$type-parameter-bound$` ([temp.param]) does not follow that `$type-parameter$`]{.addu}.

[The declaration might appear in a scope that does not contain $P$.]{.note}

[...]
:::

## [over.match.class.deduct]

When forming a deduction guide for an alias template, keep the alias template parameters that are used in the bounds of kept template parameters. Change [over.match.class.deduct]{.sref}/4:

::: {.std .wording}
[4]{.pnum} [...]

* [4.2]{.pnum} If `f` is a function template, `f'` is a function template whose template parameter list consists of all the template parameters of `A` (including their default template arguments [and bounds]{.addu}) that appear in the above deductions or (recursively) in their default template arguments [or bounds]{.addu}, followed by the template parameters of `f` that were not deduced (including their default template arguments [and bounds]{.addu}), otherwise `f'` is not a function template.

[...]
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
[...]
:::

::: addu
[a]{.pnum} A `$type-parameter$` with a `$type-parameter-bound$` declares a *bounded* type template parameter. The type denoted by the `$type-id$` of the `$type-parameter-bound$` is the *bound* of that template parameter. The bound shall be a cv-unqualified type that is not a reference type and, if it is not dependent, shall be an object type. If the template parameter appears in its own bound, each such appearance shall be in a non-deduced context ([temp.deduct.type]). If a bounded type template parameter is a template parameter pack `P`, no appearance of `P` in its bound shall be within a pack expansion, a `$pack-index-specifier$`, a `$pack-index-expression$`, or a `sizeof...` expression. In the bound of each element of `P`, the name of `P` designates that element. The bound shall not otherwise contain an unexpanded pack.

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
:::
:::

[11]{.pnum} A constant template parameter shall have one of the following (possibly cv-qualified) types: [...]
:::

Change [temp.param]{.sref}/5:

::: {.std .wording}
[5]{.pnum} A concept template parameter shall not have associated constraints ([temp.constr.decl]) [or a bounded template parameter]{.addu}.
:::

Extend [temp.param]{.sref}/19 so that template parameters deduced through a bound count as deducible:

::: {.std .wording}
[19]{.pnum} If a `$template-parameter$` of a class template, variable template, concept, or alias template has a default template argument, each subsequent `$template-parameter$` shall either have a default template argument supplied or declare a template parameter pack. If a `$template-parameter$` of a primary class template, primary variable template, concept, or alias template declares a template parameter pack, it shall be the last `$template-parameter$`. If a `$template-parameter$` of a function template declares a template parameter pack, it shall not be followed by another `$template-parameter$` unless that template parameter is deducible from the parameter-type-list ([dcl.fct]) of the function template or has a default argument ([temp.deduct]). A template parameter of a deduction guide template ([temp.deduct.guide]) that does not have a default argument shall be deducible from the parameter-type-list of the deduction guide template. [For the purposes of this paragraph, a template parameter that appears in a deduced context ([temp.deduct.type]) of the bound of a type template parameter that is deducible from the parameter-type-list is also deducible from the parameter-type-list.]{.addu}

::: example
[...]
:::
:::

## [temp.names]

Bounds are checked separately for each template argument ([temp.arg.type]), so exclude them from the substitution check in [temp.names]{.sref}/13. Otherwise, the bound of an empty pack would still have to be valid:

::: {.std .wording}
[13]{.pnum} A `$template-id$` or `$splice-specialization-specifier$` is *valid* if

* [13.1]{.pnum} there are at most as many arguments as there are parameters or a parameter is a template parameter pack ([temp.variadic]),
* [13.2]{.pnum} there is an argument for each non-deducible non-pack parameter that does not have a default `$template-argument$`,
* [13.3]{.pnum} each `$template-argument$` matches the corresponding template parameter ([temp.arg]),
* [13.4]{.pnum} substitution of each template argument into the following template parameters (if any) [, other than into their bounds ([temp.param]),]{.addu} succeeds, and
* [13.5]{.pnum} if the `$template-id$` or `$splice-specialization-specifier$` is non-dependent, the associated constraints are satisfied as specified in the next paragraph.
:::

## [temp.arg.type]

Add a new paragraph at the end of [temp.arg.type]{.sref}:

::: {.std .wording}
[1]{.pnum} A `$template-argument$` for a type template parameter shall be a `$type-id$`.

[2]{.pnum} [*Example 1*: [...] *— end example*]

[A template type argument can be an incomplete type ([basic.types.general]).]{.note}

::: addu
[3]{.pnum} If a type template parameter `T` is bounded ([temp.param]), whether a template argument `A` for `T` (including one obtained from a default template argument) matches `T` is determined as follows. If `T` is a template parameter pack, each element `A` of the template argument pack is considered separately, as the template argument for the corresponding element of `T`.

* [3.1]{.pnum} If `A` is dependent, `A` matches `T`.
* [3.2]{.pnum} Otherwise, let `U` be the bound of `T` (or of the corresponding element of `T`) after substituting the template arguments for the preceding template parameters and `A` for `T`. If this substitution fails, `A` does not match `T`.
* [3.3]{.pnum} Otherwise, if `U` is dependent, `A` matches `T`.
* [3.4]{.pnum} Otherwise, `A` matches `T` if and only if `U` is a cv-unqualified object type and removing any reference and then any top-level cv-qualifiers from `A` yields `U`.

::: example
```cpp
struct B { };
struct D : B { };

template<class T : B> struct S { };
S<B> s1;            // OK
S<const B&> s2;     // OK
S<D> s3;            // error: D is not B
template<class X> using SX = S<X>;  // OK, X is dependent
SX<D> s4;           // error: D is not B

template<class T : B> void f(T&&);
void g(D d) {
  f<B&>(d);         // OK, calls f<B&>(B&)
  f<D&>(d);         // error: D& does not match the template parameter T
}
```
:::
:::
:::

## [temp.arg.template]

A template template argument with a bounded template parameter only matches a template template parameter that has the same bound. Change [temp.arg.template]{.sref}/4:

::: {.std .wording}
[4]{.pnum} A template `$template-argument$` `A` matches a template template parameter `P` when `A` and `P` are compatible and `P` is at least as specialized as `A`, ignoring constraints on `A` if `P` is unconstrained. If `P` contains a template parameter pack, then `A` also matches `P` if each of `A`'s template parameters matches the corresponding template parameter declared in the `$template-head$` of `P`. [In either case, `A` does not match `P` if a bounded template parameter of `A` ([temp.param]) corresponds to a template parameter of `P` that is not bounded or whose bound is not equivalent ([temp.over.link]).]{.addu} Two template parameters match if they are of the same kind, for constant template parameters, their types are equivalent ([temp.over.link]), and for template template parameters, each of their corresponding template parameters matches, recursively. [...]

::: {.example .addu}
```cpp
struct B { };
template<class T : B> struct X { };
template<class T> struct Y { };

template<template<class T : B> class P> struct S { };
template<template<class T> class P> struct U { };

S<X> s1;            // OK, equivalent bounds
S<Y> s2;            // OK, Y has no bound
U<X> u1;            // error: X has a bound, but the template parameter of P does not
```
:::
:::

## [temp.variadic]

Change [temp.variadic]{.sref}/8 so a bounded pack can name itself, unexpanded, in its own bound:

::: {.std .wording}
[8]{.pnum} [...] All of the packs expanded by a pack expansion shall have the same number of arguments specified. An appearance of a name of a pack that is not expanded is ill-formed[, except in the bound of that pack ([temp.param])]{.addu}.
:::

## [temp.spec.partial.match]

A deduced template argument for a bounded template parameter of a partial specialization has to match its bound. Rebasing only happens in calls. Change [temp.spec.partial.match]{.sref}/2:

::: {.std .wording}
[2]{.pnum} A partial specialization matches a given actual template argument list if the template arguments of the partial specialization can be deduced from the actual template argument list ([temp.deduct]), [the deduced template arguments match the template parameters of the partial specialization ([temp.arg]),]{.addu} and the deduced template arguments satisfy the associated constraints of the partial specialization, if any ([temp.constr.decl]).

::: example
[...]
:::

::: {.example .addu}
```cpp
struct B { };
struct D : B { };
template<class T> struct S { static constexpr int value = 0; };
template<class T : B> struct S<T*> { static constexpr int value = 1; };

static_assert(S<B*>::value == 1);
static_assert(S<D*>::value == 0);     // T is deduced as D, which does not match its bound B
```
:::
:::

## [temp.over.link]

Bounds are part of the template head, so they must match in redeclarations. Two template heads whose bounds differ are distinct, even when they accept the same template argument lists, because bounds affect deduction. Change [temp.over.link]{.sref}/6 and /7:

::: {.std .wording}
[6]{.pnum} Two `$template-head$`s are *equivalent* if their `$template-parameter-list$`s have the same length, corresponding `$template-parameter$`s are equivalent and are both declared with `$type-constraint$`s that are equivalent if either `$template-parameter$` is declared with a `$type-constraint$`, [corresponding `$template-parameter$`s are both declared with `$type-parameter-bound$`s whose bounds are equivalent if either `$template-parameter$` is declared with a `$type-parameter-bound$`,]{.addu} and if either `$template-head$` has a `$requires-clause$`, they both have `$requires-clause$`s and the corresponding `$constraint-expression$`s are equivalent. Two `$template-parameter$`s are *equivalent* under the following conditions: [...]

When determining whether types or `$type-constraint$`s are equivalent, the rules above are used to compare expressions involving template parameters. Two `$template-head$`s are *functionally equivalent* if they accept and are satisfied by ([temp.constr.constr]) the same set of template argument lists [and their corresponding template parameters either are both unbounded or have equivalent bounds]{.addu}.

[7]{.pnum} If the validity or meaning of the program depends on whether two constructs are equivalent, and they are functionally equivalent but not equivalent, the program is ill-formed, no diagnostic required. Furthermore, if two declarations `$A$` and `$B$` of function templates

* [7.1]{.pnum} introduce the same name,
* [7.2]{.pnum} have corresponding signatures ([basic.scope.scope]),
* [7.3]{.pnum} would declare the same entity, when considering `$A$` and `$B$` to correspond in that determination ([basic.link]), and
* [7.4]{.pnum} [accept and are satisfied by the same set of template argument lists]{.rm} [have functionally equivalent `$template-head$`s]{.addu},

but do not correspond, the program is ill-formed, no diagnostic required.
:::

## [temp.func.order]

Change [temp.func.order]{.sref}/2:

::: {.std .wording}
[2]{.pnum} Partial ordering selects which of two function templates is more specialized than the other by transforming each template in turn (see next paragraph) and performing template argument deduction using the function type. The deduction process determines whether one of the templates is more specialized than the other. If so, the more specialized template is the one chosen by the partial ordering process. If both deductions succeed, the partial ordering [selects the more constrained template (if one exists)]{.rm} [considers bounds and constraints]{.addu} as determined below.
:::

For partial ordering, a bounded template parameter is replaced by its bound. Packs, and bounds that name their own parameter, are left alone; the tie-breakers in /8 handle those. Change [temp.func.order]{.sref}/3:

::: {.std .wording}
[3]{.pnum} [For the purposes of partial ordering, the function type of a template is the function type in which every bounded type template parameter ([temp.param]) that is not a template parameter pack, and whose bound does not contain that template parameter, is replaced by its bound, repeatedly until no such template parameter remains.]{.addu} To produce the transformed template, for each type, constant, type template, variable template, or concept template parameter (including template parameter packs ([temp.variadic]) thereof) synthesize a unique type, value, class template, variable template, or concept, respectively, and substitute it for each occurrence of that parameter in the function type of the template. The type replacing a placeholder in the type of the value synthesized for a constant template parameter is a unique synthesized type. [Bounds are not checked against the synthesized types, and are not otherwise considered when performing deduction against the transformed template ([temp.deduct.partial]).]{.addu}

::: {.example .addu}
```cpp
template<class... Ts> struct tuple { };
template<class T> concept C = true;

template<C T> int f(T&&);                                   // #1
template<class... Us, class Tuple : tuple<Us...>> int f(Tuple&&);  // #2, ordered as f(tuple<Us...>&&)

int i = f(tuple<int>());    // OK, calls #2
```
:::
:::

When neither template is more specialized after replacing bounded parameters as in /3, bounds are compared alongside constraints. A template is more specialized if it is at least as bounded and at least as constrained as the other, and strictly more of one. Change [temp.func.order]{.sref}/8:

::: {.std .wording}
[8]{.pnum} If deduction against the other template succeeds for both transformed templates, [bounds and]{.addu} constraints can be considered as follows[, where a template `F1` is *at least as bounded as* a template `F2` if each bounded template parameter ([temp.param]) of `F2` corresponds to a bounded template parameter of `F1`]{.addu}:

* [8.1]{.pnum} If their `$template-parameter-list$`s (possibly including `$template-parameter$`s invented for an abbreviated function template ([dcl.fct])) or function parameter lists differ in length, neither template is more specialized than the other.
* [8.2]{.pnum} Otherwise:
  * [8.2.1]{.pnum} If exactly one of the templates was considered by overload resolution via a rewritten candidate with reversed order of parameters:
    * [8.2.1.1]{.pnum} If, for either template, some of the template parameters are not deducible from their function parameters, neither template is more specialized than the other.
    * [8.2.1.2]{.pnum} If there is either no reordering or more than one reordering of the associated `$template-parameter-list$` such that
      * [8.2.1.2.1]{.pnum} the corresponding `$template-parameter$`s of the `$template-parameter-list$`s are equivalent and
      * [8.2.1.2.2]{.pnum} the function parameters that positionally correspond between the two templates are of the same type,

      neither template is more specialized than the other.
  * [8.2.2]{.pnum} Otherwise, if the corresponding `$template-parameter$`s of the `$template-parameter-list$`s are not equivalent ([temp.over.link]) or if the function parameters that positionally correspond between the two templates are not of the same type, neither template is more specialized than the other.
* [8.3]{.pnum} Otherwise, if the context in which the partial ordering is done is that of a call to a conversion function and the return types of the templates are not the same, then neither template is more specialized than the other.
* [8.a]{.pnum} [Otherwise, if two corresponding template parameters (after any reordering described above) both have bounds ([temp.param]) and those bounds are not equivalent, neither template is more specialized than the other.]{.addu}
* [8.4]{.pnum} Otherwise, if one template is [more constrained than the other ([temp.constr.order]), the more constrained]{.rm} [at least as bounded and at least as constrained ([temp.constr.order]) as the other, and the other is not both at least as bounded and at least as constrained as the first, the first]{.addu} template is more specialized than the other.
* [8.5]{.pnum} Otherwise, neither template is more specialized than the other.

::: example
[...]
:::

::: {.example .addu}
```cpp
template<class... Ts> constexpr int f(Ts...) { return 0; }
template<class... Ts : int> constexpr int f(Ts...) { return 1; }
static_assert(f(1, 2) == 1);    // the bounded template is more bounded

template<class T> concept C = true;
template<C... Ts> constexpr int g(Ts...) { return 0; }
template<class... Ts : int> constexpr int g(Ts...) { return 1; }
int x = g(1, 2);                // error: ambiguous, one template is more constrained and the other is more bounded
```
:::
:::

## [temp.concept]

Change [temp.concept]{.sref}/4:

::: {.std .wording}
[4]{.pnum} A concept shall not have associated constraints ([temp.constr.decl]) [or a bounded template parameter ([temp.param])]{.addu}.
:::

## [temp.res.general]

Add bounds to the type-only contexts in [temp.res.general]{.sref}/4, alongside default template arguments:

::: {.std .wording}
[4]{.pnum} A *type-only context* is defined as follows: A qualified or unqualified name is said to be in a type-only context if it is the terminal name of

* [4.1]{.pnum} [...]
* [4.3]{.pnum} a `$type-specifier$` of a
  * [4.3.1]{.pnum} `$new-type-id$`,
  * [4.3.2]{.pnum} `$defining-type-id$`,
  * [4.3.3]{.pnum} `$conversion-type-id$`,
  * [4.3.4]{.pnum} `$trailing-return-type$`,
  * [4.3.5]{.pnum} default argument [or `$type-parameter-bound$`]{.addu} of a `$type-parameter$`, or
  * [4.3.6]{.pnum} `$type-id$` of a `static_cast`, `const_cast`, `reinterpret_cast`, or `dynamic_cast`, or
* [4.4]{.pnum} [...]
:::

## [temp.deduct.general]

Change [temp.deduct.general]{.sref}/5. The new text goes after the existing example and before the sentence starting "When all template arguments have been deduced":

::: {.std .wording}
[5]{.pnum} The resulting substituted and adjusted function type is used as the type of the function template for template argument deduction. If a template argument has not been deduced and its corresponding template parameter has a default argument, the template argument is determined by substituting the template arguments determined for preceding template parameters into the default argument. If the substitution results in an invalid type, as described above, [or the resulting template argument does not match its template parameter ([temp.arg]),]{.addu} type deduction fails.

::: example
```cpp
template <class T, class U = double>
void f(T t = 0, U u = 0);

void g() {
  f(1, 'c');        // f<int,char>(1,'c')
  f(1);             // f<int,double>(1,0)
  f();              // error: T cannot be deduced
  f<int>();         // f<int,double>(0,0)
  f<int,char>();    // f<int,char>(0,0)
}
```
:::

::: addu
For types `D` and `U`, the type *`D` rebased onto `U`* is:

* if `D` is "`$cv$ C`", "lvalue reference to `$cv$ C`", or "rvalue reference to `$cv$ C`", where `C` is `U` or a class derived ([class.derived]) from `U`, "`$cv$ U`", "lvalue reference to `$cv$ U`", or "rvalue reference to `$cv$ U`", respectively;
* otherwise, `U`.

In the context of a function call, each template argument `D` deduced for a bounded type template parameter `T` ([temp.param]) is adjusted as follows before the template arguments deduced for `T` are combined ([temp.deduct.type]) and before the template arguments for subsequent template parameters are determined. If `T` is a template parameter pack, each element of the deduced template argument pack is adjusted separately, as the template argument for the corresponding element of `T`.

Let `S` be the source type for this deduction ([temp.deduct.call]), if any, and `D` otherwise. Let `U` be the bound of `T` after substituting the template arguments determined for preceding template parameters and `S` for `T`. If this substitution fails or `U` is not a cv-unqualified object type, type deduction fails. Otherwise, the adjusted template argument is `D` rebased onto `U`.

Outside the context of a function call, if a template argument deduced for a bounded type template parameter does not match that template parameter ([temp.arg.type]), type deduction fails.

::: example
```cpp
struct B { };
struct D : B { };

template<class T = int, class... Ts : std::type_identity_t<T>>
  void pick(Ts...);
pick(1, 2.5, 'c');      // calls pick<int, int, int, int>

template<class R : std::span<const std::ranges::range_value_t<R>>>
  void j(R);
std::vector<int> v;
j(v);                   // S is std::vector<int>&; calls j<std::span<const int>>
const int a[5] = {};
j(a);                   // S is const int(&)[5]; calls j<std::span<const int>>
j(42);                  // error: substituting int into the bound of R fails

template<class T : B> void k(T);
void (*p)(D) = k;       // error: T is deduced as D, which does not match its bound B
```

`D&` rebased onto `B` is `B&`, `const D` rebased onto `B` is `const B`, and `const char*` rebased onto `std::string` is `std::string`.
:::
:::

When all template arguments have been deduced or obtained from default template arguments, all uses of template parameters in the template parameter list of the template [, other than in bounds,]{.addu} are replaced with the corresponding deduced or default argument values. [...]
:::

## [temp.deduct.call]

Change [temp.deduct.call]{.sref}/1:

::: {.std .wording}
[1]{.pnum} [...] In the `P′[N]` case, if `N` is a constant template parameter, `N` is deduced from the length of the initializer list. Otherwise, [except as specified below for bounded type template parameters,]{.addu} an initializer list argument causes the parameter to be considered a non-deduced context ([temp.deduct.type]). [...]
:::

Add a new paragraph after [temp.deduct.call]{.sref}/3:

::: {.std .wording}
[3]{.pnum} If `P` is a cv-qualified type, the top-level cv-qualifiers of `P`'s type are ignored for type deduction. If `P` is a reference type, the type referred to by `P` is used for type deduction.

::: example
[...]
:::

A *forwarding reference* is an rvalue reference to a cv-unqualified template parameter that does not represent a template parameter of a class template (during class template argument deduction ([over.match.class.deduct])). If `P` is a forwarding reference and the argument is an lvalue, the type "lvalue reference to `A`" is used in place of `A` for type deduction.

::: example
[...]
:::

::: addu
[3+]{.pnum} If removing any reference and then any top-level cv-qualifiers from `P` yields a bounded type template parameter `T` ([temp.param]), let `U` be the bound of `T` after substituting the explicitly-specified template arguments. If `P` is the type of a function parameter pack, `T` is a template parameter pack, and `U` is instead the bound of the element of `T` being deduced. If this substitution fails, or yields a non-dependent type that is not a cv-unqualified object type, type deduction fails. Otherwise:

* [3+.1]{.pnum} If the argument is an initializer list, then if `U` is not dependent, `U` is used in place of `A`. Otherwise, the parameter is a non-deduced context.
* [3+.2]{.pnum} Otherwise, if `U` contains template parameters that participate in template argument deduction, template arguments are also deduced from `U` as described in [temp.deduct.type]. For this, `U` is used as `P`, and `A` (as transformed above) with any reference and then any top-level cv-qualifiers removed is used as `A`. If `U` has the form `$simple-template-id$` or `typename`@~opt~@ `$splice-specialization-specifier$`, the `A` used for this deduction can be a class derived from the deduced `A`, as described below. `T` itself is deduced from `A` as usual.
* [3+.3]{.pnum} Otherwise, if `U` is not dependent, `A` rebased onto `U` ([temp.deduct.general]) is used in place of `A`.

If `T` is deduced from such a `P` and an argument that has a type, let `B` be the type of the argument before the transformations described above. The *source type* for this deduction is "lvalue reference to `B`" if the argument is an lvalue and `B` otherwise.

[In other words, the source type is the type that would be deduced for `X` if `P` were the forwarding reference `X&&`. It is used only when substituting for `T` in its own bound ([temp.deduct.general]).]{.note}

When determining whether the deduced `A` is identical to `A` (see below), the deduced `A` for such a `P` is formed from the template argument deduced for `T` from this `P/A` pair before it is rebased onto its bound ([temp.deduct.general]). For any other `P`, it is formed from the template arguments after rebasing.

::: example
```cpp
struct B { };
struct D : B { };
struct X { };
D d;

template<class T : B> void f(T&&);
f(d);                     // calls f<B&>(B&)
f(D());                   // calls f<B>(B&&)
f(static_cast<const D&>(d)); // calls f<const B&>(const B&)
f(X());                   // error: the candidate f<B>(B&&) is not viable

template<class T : B> void g(T);
g(d);                     // calls g<B>(B), slicing d

template<class T : B> void k(const T&);
k(d);                     // calls k<B>(const B&)

template<class T : std::string> void h(T&&);
h("hello");               // calls h<std::string>(std::string&&)
h({'h', 'i'});            // calls h<std::string>(std::string&&)

template<class... Ts> struct tuple { };
struct DT : tuple<int, char> { };
struct C { operator tuple<int>() const; };

template<class... Us, class Tuple : tuple<Us...>> void m(Tuple&&);
m(DT());                  // OK, Us is int, char and Tuple is tuple<int, char>
m(C());                   // error: Us cannot be deduced, because conversion functions are not considered

template<class T, class... Ts : T> T sum(Ts...);
sum(1, 2, 3);             // calls sum<int, int, int, int>
sum(1, 2.5);              // error: T deduced as both int and double
sum<double>(1, 2.5);      // calls sum<double, double, double>

template<class R : std::span<const std::ranges::range_value_t<R>>>
  void both(R, R);
int a[3];
const int b[5] = {};
both(a, b);               // OK, both adjusted arguments are std::span<const int>
both(a, "abc");           // error: std::span<const int> and std::span<const char> differ
```
:::
:::

[4]{.pnum} In general, the deduction process attempts to find template argument values that will make the deduced `A` identical to `A` (after the type `A` is transformed as described above). However, there are three cases that allow a difference: [...]
:::

Update the note in [temp.deduct.call]{.sref}/5:

::: {.std .wording}
[5]{.pnum} These alternatives are considered only if type deduction would otherwise fail. If they yield more than one possible deduced `A`, the type deduction fails.

[If a template parameter is not used in any of the function parameters of a function template, or is used only in a non-deduced context, its corresponding `$template-argument$` cannot be deduced from a function call [(other than through a bound ([temp.deduct.type]))]{.addu} and the `$template-argument$` must be explicitly specified.]{.note}
:::

## [temp.deduct.type]

Clarify when deductions are combined in [temp.deduct.type]{.sref}/2 and add a paragraph after it for deduction through bounds in contexts other than those covered by [temp.deduct.call]:

::: {.std .wording}
[2]{.pnum} In some cases, the deduction is done using a single set of types `P` and `A`, in other cases, there will be a set of corresponding types `P` and `A`. Type deduction is done independently for each `P/A` pair, and the deduced template argument values are then combined [after any adjustment for bounded type template parameters ([temp.deduct.general])]{.addu}. If type deduction cannot be done for any `P/A` pair, or if for any pair the deduction leads to more than one possible set of deduced values, or if different pairs yield different deduced values [after any such adjustment]{.addu}, or if any template argument remains neither deduced nor explicitly specified, template argument deduction fails. The type of a type parameter is only deduced from an array bound if it is not otherwise deduced.

::: addu
[2+]{.pnum} If a type `D` is deduced for a bounded type template parameter `T` ([temp.param]), and the bound of `T`, after substituting the explicitly-specified template arguments, contains template parameters that participate in template argument deduction, there is an additional `P/A` pair. Its `P` is that bound, and its `A` is `D` with any reference and then any top-level cv-qualifiers removed. This does not apply during partial ordering ([temp.deduct.partial]), or when `D` is deduced from a function call for a function parameter whose type, after removing any reference and then any top-level cv-qualifiers, is `T` ([temp.deduct.call]).

::: example
```cpp
template<class... Ts> struct tuple { };
template<class T> struct box { };
struct DT : tuple<int, char> { };

template<class... Us, class Tuple : tuple<Us...>> int m(Tuple&&);
int (*p1)(tuple<int, char>&&) = &m;     // OK, Tuple is tuple<int, char> and Us is int, char
int (*p2)(DT&&) = &m;                   // error: DT does not match tuple<Us...>

template<class... Us, class Tuple : tuple<Us...>> int n(box<Tuple>);
int i = n(box<tuple<int>>());           // OK, Tuple is tuple<int> and Us is int

template<class T, class U : T, class V : U> T chain(V);
int j = chain(1);                       // OK, V, U, and T are all int
```
:::
:::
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
