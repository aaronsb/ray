#pragma once
#include "physics_scene.h"

namespace parametric {
struct SceneVariable {
    double value, minimum, maximum;
    SExpList options;

    SExp resolve() const { return options.empty() ? SExp(value) : options.at(size_t(value)); }

    // The override protocol uses zero-based indices for choices.
    static SceneVariable choice(const SExp& form, const std::map<std::string, double>& overrides) {
        const auto name = PhysicsScene::symbol(form[1]);
        if (name.front() == '$' || form.size() < 4)
            throw std::runtime_error("Expected (choice name default alternative ...)");
        SceneVariable result{0, 0, double(form.size() - 3)};
        for (size_t i = 2; i < form.size(); ++i) {
            const auto& option = form[i];
            if (option.isList() || (option.isSymbol() && PhysicsScene::symbol(option).front() == '$'))
                throw std::runtime_error("Invalid option for " + name);
            result.options.push_back(option);
        }
        if (overrides.count(name))
            result.value = overrides.at(name);
        if (!(result.value >= 0 && result.value <= result.maximum &&
              std::floor(result.value) == result.value))
            throw std::runtime_error("Invalid choice for " + name);
        return result;
    }
};

struct SceneControls {
    struct Button {
        std::string label, op, target;
    };
    std::vector<Button> buttons;
    void add(const SExp& form) {
        PhysicsScene::arity(form, 2);
        auto label = PhysicsScene::symbol(form[1]);
        for (auto& b : buttons)
            if (b.label == label)
                throw std::runtime_error("Duplicate control " + label);
        auto& command = form[2];
        const auto op = command.head();
        bool named = op == "emit" || op == "spawn" || op == "call" || op == "repeat";
        if (!named && op != "pause" && op != "restart" && op != "clear" && op != "reset")
            throw std::runtime_error("Unknown control command " + op);
        PhysicsScene::arity(command, named ? 1 : 0);
        buttons.push_back({label, op, named ? PhysicsScene::symbol(command[1]) : ""});
    }
    void validate(const PhysicsScene& scene) const {
        for (const auto& b : buttons) {
            if (!scene.active() || (b.op == "call" && !scene.actions.count(b.target)) ||
                (b.op == "spawn" && !scene.bodies.count(b.target)) ||
                ((b.op == "emit" || b.op == "repeat") &&
                 std::none_of(scene.emitters.begin(), scene.emitters.end(),
                              [&](auto& e) { return e.name == b.target; })))
                throw std::runtime_error("Invalid control target for " + b.label);
        }
    }
};
} // namespace parametric
