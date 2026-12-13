#include <concepts>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

template <class T, class U> constexpr bool same = std::is_same_v<T, U>;
struct B { };
struct D : B { };
struct X { };
D d;

// 1. a type: T is always some cvref B, never D
template <class T : B> T&& f(T&& t);
static_assert(same<decltype(f(d)),                   B&>);
static_assert(same<decltype(f(std::as_const(d))),    B const&>);
static_assert(same<decltype(f(D())),                 B&&>);
template <class A> concept can_f = requires (A a) { f(a); };
static_assert(not can_f<X>);

// 2. conversions are allowed when the bound has nothing to deduce
template <class T : std::string> T&& g(T&& s);
static_assert(same<decltype(g("hi")),        std::string&&>);   // converts, T = std::string
static_assert(same<decltype(g({'h', 'i'})),  std::string&&>);   // braced-init-list initializes the bound
template <class A> concept can_g = requires (A a) { g(a); };
static_assert(not can_g<int>);

// 3. by value and const&
template <class T : B> T by_value(T);
static_assert(same<decltype(by_value(d)), B>);                  // sliced, but one instantiation
template <class T : B> T by_cref(T const&);
static_assert(same<decltype(by_cref(d)), B>);

// 4. a template: deduces through derived, not through conversion functions
template <class... Ts> struct tuple { };
struct DT : tuple<int, char> { };
struct C { operator tuple<int>() const; };
template <class... Us, class Tuple : tuple<Us...>> Tuple&& h(Tuple&&);
static_assert(same<decltype(h(DT())), tuple<int, char>&&>);
template <class A> concept can_h = requires (A a) { h(std::move(a)); };
static_assert(not can_h<C>);

// 5. explicit template arguments (f is from section 1)
template <class A> concept explicit_f = requires { f<A>(d); };
static_assert(explicit_f<B&>);
static_assert(not explicit_f<D&>);
template <class T, class... Ts : T> T sum(Ts...);
static_assert(same<decltype(sum(1, 2, 3)), int>);
template <class... A> concept can_sum = requires (A... a) { sum(a...); };
static_assert(not can_sum<int, double>);                        // T must agree
static_assert(same<decltype(sum<double>(1, 2.5)), double>);     // T explicit: now converts

// 6. homogeneous packs
template <class... Ts : int> constexpr int add(Ts... is) { return (is + ... + 0); }
static_assert(add(1, 2.5, 3) == 6);  // 2.5 converts to int

// 7. in your own bound, you name the forwarding deduction
template <class R : std::span<std::ranges::range_value_t<R> const>> R view(R);
std::vector<int> v;
std::string str;
static_assert(same<decltype(view(v)), std::span<int const>>);
static_assert(same<decltype(view(std::move(v))), std::span<int const>>);
static_assert(same<decltype(view(std::string())), std::span<char const>>);
static_assert(same<decltype(view("hello")), std::span<char const>>);
int a[5];
int const b[10] = {};
static_assert(same<decltype(view(a)), std::span<int const>>);
static_assert(same<decltype(view(b)), std::span<int const>>);
std::span<int const> s = a;
static_assert(same<decltype(view(s)), std::span<int const>>);
static_assert(same<decltype(view(std::move(s))), std::span<int const>>);

template <class R : std::span<std::ranges::range_value_t<R> const>> R both(R, R);
static_assert(same<decltype(both(v, a)), std::span<int const>>);
static_assert(same<decltype(both(a, b)), std::span<int const>>);
template <class A, class B> concept can_both = requires (A& x, B& y) { both(x, y); };
static_assert(not can_both<int[5], double[5]>);

template <class S : std::conditional_t<std::is_lvalue_reference_v<S>,
                                       std::string_view, std::string>>
S text(S);
static_assert(same<decltype(text(str)), std::string_view>);
static_assert(same<decltype(text(std::move(str))), std::string>);

template <class A> concept can_view = requires (A a) { view(a); };
static_assert(not can_view<int>);

// 8. class templates and default arguments: no conversions
template <class T : B> struct S { };
S<B const&> s1;
// S<D> s2;  // error: D isn't some B
template <class T : int = long> void dflt();
// dflt();   // error: long isn't some int

// 9. nested uses don't convert
template <class T : B> T* ptr(T*);
template <class A> concept can_ptr = requires (A a) { ptr(a); };
static_assert(can_ptr<B*>);
static_assert(not can_ptr<D*>);
template <class T> struct box { };
template <class... Us, class Tuple : tuple<Us...>> constexpr int boxed(box<Tuple>) { return sizeof...(Us); }
static_assert(boxed(box<tuple<int, char>>()) == 2);

// 10. outside of calls: must match exactly, still deduces through the bound
template <class... Us, class Tuple : tuple<Us...>> constexpr int m(Tuple&&) { return sizeof...(Us); }
constexpr int (*pm)(tuple<int, char>&&) = &m;
static_assert(pm({}) == 2);
template <class T : B> void k(T);
template <class P> concept addr_k = requires { static_cast<P>(&k); };
static_assert(addr_k<void(*)(B)>);
static_assert(not addr_k<void(*)(D)>);

// 11. partial ordering
template <class T> constexpr int po(T&&) { return 0; }
template <class T : B> constexpr int po(T&&) { return 1; }
static_assert(po(B()) == 1);     // tie, bounded is more specialized
static_assert(po(D()) == 0);     // T&& binds D exactly: better conversion
template <std::ranges::range R> constexpr int pr(R&&) { return 0; }
template <class S : std::string> constexpr int pr(S&&) { return 1; }
static_assert(pr(str) == 1);
template <class... Ts> constexpr int pk(Ts...) { return 0; }
template <class... Ts : int> constexpr int pk(Ts...) { return 1; }
static_assert(pk(1, 2) == 1);
template <class T> concept Any = true;
template <Any... Ts> constexpr int q(Ts...) { return 0; }
template <class... Ts : int> constexpr int q(Ts...) { return 1; }
// q(1, 2);  // error: ambiguous, one is more constrained and the other more bounded

// 12. partial specializations
template <class T> struct trait { static constexpr int value = 0; };
template <class T : B> struct trait<T*> { static constexpr int value = 1; };
static_assert(trait<B*>::value == 1);
static_assert(trait<D*>::value == 0);

int main() { }
