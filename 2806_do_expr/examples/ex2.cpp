#include <expected>
#include <array>
#include <memory>
#include <meta>
#include <iostream>

namespace std::meta {
    consteval auto remove_rvalue_reference(info ty) -> info {
        return is_rvalue_reference_type(ty)
            ? remove_reference(ty)
            : ty;
    }

    consteval auto current_function(access_context ctx = access_context::current()) -> info {
        info scope = ctx.scope();
        while (true) {
            if (is_function(scope)) {
                return scope;
            }
            if (is_namespace(scope)) {
                throw "bad";
            }
            scope = parent_of(scope);
        }
    }
}

#define FWD(e) static_cast<decltype(e)&&>(e)

template <class T> struct try_traits;
template <class T, class E>
struct try_traits<std::expected<T, E>> {
    static constexpr auto should_continue(std::expected<T, E> const& e) -> bool {
        return e.has_value();
    }

    static constexpr auto extract_continue([[clang::lifetimebound]] auto&& e) -> auto&& {
        return *FWD(e);
    }

    static constexpr auto extract_break([[clang::lifetimebound]] auto&& e) -> auto&& {
        return FWD(e).error();
    }

    static constexpr auto from_break(auto&& err) {
        return std::expected<T, E>(std::unexpect, FWD(err));
    }
};

#ifdef NEVER_XVALUE
#define MAYBE_DECAY_XVALUE(expr) \
    static_cast<[: remove_rvalue_reference(^^decltype((expr))) :]>(expr)
#else
#define MAYBE_DECAY_XVALUE(expr) expr
#endif

#define TRY(e) do [__r=e] -> decltype(auto) {                       \
    using CT = try_traits<std::remove_cvref_t<decltype(__r)>>;      \
    using RT = try_traits<typename                                  \
        [: return_type_of(std::meta::current_function()) :]>;       \
    if (not CT::should_continue(__r)) [[unlikely]] {                \
        return RT::from_break(CT::extract_break(FWD(__r)));         \
    }                                                               \
    do return MAYBE_DECAY_XVALUE(CT::extract_continue(FWD(__r)));   \
}


#define TRY_STMT(tgt, e)                                          \
    auto&& __r = e;                                               \
    using CT = try_traits<std::remove_cvref_t<decltype(__r)>>;    \
    using RT = try_traits<typename                                \
        [: return_type_of(std::meta::current_function()) :]>;     \
    if (not CT::should_continue(__r)) {                           \
        return RT::from_break(CT::extract_break(FWD(__r)));       \
    }                                                             \
    tgt = CT::extract_continue(FWD(__r))

enum class E { };
template <class T>
auto get_data() -> std::expected<T, E>;

auto f1() -> std::expected<int, E> {
    auto&& data = TRY(get_data<int>()); // <== warning about dangling reference on this line
    return data;
}

auto consume(int x) -> int { return x; }

auto f2() -> std::expected<int, E> {
    auto&& data = consume(TRY(get_data<int>())); // <== no warning here
    return data;
}

// ce: clang_barry -std=c++29 -freflection -Wall -Wextra