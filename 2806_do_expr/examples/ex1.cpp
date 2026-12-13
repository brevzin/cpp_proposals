#include <vector>
#include <span>
#include <expected>
#include <string>
#include <iostream>
#include <algorithm>

#define FWD(e) static_cast<decltype(e)&&>(e)
#define TRY(e) do [__r = e] {                               \
    if (not __r) return std::unexpected(FWD(__r).error());  \
    do return *FWD(__r);                                    \
}

template <class T>
struct Vec : std::vector<T> {
    Vec(std::initializer_list<T> lst) : std::vector<T>(lst) { std::cout << "Vec(init_list<T>)\n"; }
    ~Vec() { std::cout << "~Vec()\n"; }
};

auto get_data(bool b) -> Vec<int> {
    std::cout << "--- in get_data() ---\n";
    if (b) {
        return {1, 2, 3, 4, 5};
    } else {
        return {1, 2};
    }
}

auto find_interesting(Vec<int> const& v) -> std::expected<std::span<int const>, std::string>
{
    std::cout << "--- in find_interesting() ---\n";
    if (v.size() >= 5) {
        return std::span(v).subspan(1);
    } else {
        return std::unexpected("bad");
    }
}

auto best_of(std::span<int const> s) -> int {
    std::cout << "--- in best_of() ---\n";
    return std::ranges::min(s);
}

auto do_something(bool b) -> std::expected<int, std::string> {
    std::cout << "--- in do_something() ---\n";
    int value = best_of(TRY(find_interesting(get_data(b))));
    std::cout << "--- got value ---\n";
    return value;
}

auto main() -> int {
    for (bool flag : {true, false}) {
        std::cout << "flag=" << flag << '\n';
        auto r = do_something(flag);
        if (r) {
            std::cout << "value: " << *r << '\n';
        } else {
            std::cout << "error: " << r.error() << '\n';
        }
        std::cout << "\n\n";
    }
}

// ce: clang_barry -std=c++29 -freflection
