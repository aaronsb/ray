#include "../src/apps/ray/shader_budget.h"
int main() {
    constexpr auto g = ShaderBudget::GiB;
    for (auto n : {0,4,8,16,24}) {
        auto head = ShaderBudget::forDevice(n*g,0,32);
        auto full = ShaderBudget::forDevice(n*g,(n+1)*g,32);
        if (!head.foreground || full.foreground != 1 || full.background) return 1;
        if (head.background != (n <= 4 ? 0u : n == 8 ? 1u : 2u)) return 2;
        if (head.reserve != std::max(g,n*g/4)) return 3;
        if (n && ShaderBudget::forDevice(n*g,n*g-head.reserve,32).background) return 4;
        if (ShaderBudget::forDevice(n*g,0,1).background) return 5;
    }
    return 0;
}
