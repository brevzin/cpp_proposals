#include <string_view>

#ifdef __clang__
#include <debugging>
using std::constexpr_print_str;
#else
// GCC 16 provides the builtin but not the library interface.
constexpr void constexpr_print_str(std::string_view msg) noexcept {
    if consteval {
        __builtin_constexpr_diag(0, "", msg);
    }
}
#endif

struct C {
    std::string_view dtor;
    constexpr C(std::string_view ctor, std::string_view dtor) : dtor(dtor) {
        constexpr_print_str(ctor);
    }
    constexpr ~C() {
        constexpr_print_str(dtor);
    }
};

auto f(int i) -> int {
    constexpr C c1("ctor c1", "dtor c1");
    constexpr C c2("ctor c2", "dtor c2");
    return i;
}

auto main() -> int {
    int x = f(1);
    int y = f(2);
    return x + y;
}

// ce: g162 -std=c++26
// ce: clang_barry -std=c++29 -freflection
