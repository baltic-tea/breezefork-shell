#include "test_runner.h"

#include "shell/script/binding_types.hpp"
#include "shell/script/binding_types_breeze_ui.h"
#include "shell/contextmenu/menu_render.h"
#include "shell/contextmenu/menu_widget.h"
#include "breeze_ui/ui.h"

SHELL_TEST(widget_tree_rejects_invalid_edits_and_preserves_owner) {
    using js_widget = mb_shell::js::breeze_ui::js_widget;
    auto make = [] { return std::make_shared<js_widget>(
        std::make_shared<ui::flex_widget>()); };
    auto parent = make();
    auto other = make();
    auto child = make();
    auto leaf = make();
    ui::render_target target;
    parent->$widget->owner_rt = &target;

    parent->append_child(child);
    child->append_child(leaf);
    other->remove_child(child);
    SHELL_CHECK(child->$widget->owner_rt == &target);
    SHELL_CHECK(leaf->$widget->owner_rt == &target);
    SHELL_CHECK(child->$widget->parent == parent->$widget.get());

    parent->append_child(child);
    other->append_child(child);
    leaf->append_child(parent);
    other->append_child(other);
    SHELL_CHECK(parent->$widget->children.size() == 1);
    SHELL_CHECK(other->$widget->children.empty());
    SHELL_CHECK(leaf->$widget->children.empty());

    auto sibling = make();
    parent->append_child_after(sibling, 100000);
    SHELL_CHECK(parent->$widget->children.back() == sibling->$widget);
    auto first = make();
    parent->append_child_after(first, -100000);
    SHELL_CHECK(parent->$widget->children.front() == first->$widget);

    parent->remove_child(child);
    SHELL_CHECK(child->$widget->parent == nullptr);
    SHELL_CHECK(child->$widget->owner_rt == nullptr);
    SHELL_CHECK(leaf->$widget->owner_rt == nullptr);
    other->append_child(child);
    SHELL_CHECK(child->$widget->parent == other->$widget.get());
}

SHELL_TEST(abandoned_popup_releases_only_its_root) {
    auto target = std::make_shared<ui::render_target>();
    target->root = std::make_shared<ui::widget>();
    target->root->owner_rt = target.get();
    auto other = std::make_shared<ui::widget>();
    auto abandoned = std::make_shared<ui::widget>();
    auto descendant = std::make_shared<ui::widget>();
    target->root->add_child(other);
    target->root->add_child(abandoned);
    abandoned->add_child(descendant);

    {
        mb_shell::menu_render render(target, std::nullopt);
        render.attached_root = abandoned;
    }

    SHELL_CHECK(target->root->children.size() == 1);
    SHELL_CHECK(target->root->children.front() == other);
    SHELL_CHECK(other->owner_rt == target.get());
    SHELL_CHECK(abandoned->parent == nullptr);
    SHELL_CHECK(abandoned->owner_rt == nullptr);
    SHELL_CHECK(descendant->owner_rt == nullptr);
    SHELL_CHECK(!mb_shell::menu_render::current.has_value());
}

SHELL_TEST(menu_controller_append_widget_after_rejects_invalid_and_clamps_indices) {
    using js_widget = mb_shell::js::breeze_ui::js_widget;
    auto menu = std::make_shared<mb_shell::menu_widget>(true);
    ui::render_target target;
    menu->owner_rt = &target;
    auto ctrl = std::make_shared<mb_shell::js::menu_controller>(menu);

    auto make = [] {
        return std::make_shared<js_widget>(std::make_shared<ui::flex_widget>());
    };
    auto first = make();
    auto last = make();
    auto middle = make();
    auto otherParent = make();
    auto occupied = make();
    otherParent->append_child(occupied);

    ctrl->append_widget_after(first, -1);
    SHELL_CHECK(menu->children.size() == 1);
    SHELL_CHECK(first->$widget->owner_rt == &target);

    // Duplicate attach, already-parented widget, and ancestor cycle must fail cleanly.
    ctrl->append_widget_after(first, 0);
    ctrl->append_widget_after(occupied, 0);
    ctrl->append_widget_after(std::make_shared<js_widget>(menu), 0);
    SHELL_CHECK(menu->children.size() == 1);
    SHELL_CHECK(occupied->$widget->parent == otherParent->$widget.get());

    // Negative and oversized indices clamp without modulo wrap or UB.
    ctrl->append_widget_after(last, 100000);
    ctrl->append_widget_after(middle, -100000);
    SHELL_CHECK(menu->children.size() == 3);
    SHELL_CHECK(menu->children.front()->downcast<mb_shell::menu_item_custom_widget>()->custom_widget == middle->$widget);
    SHELL_CHECK(menu->children.back()->downcast<mb_shell::menu_item_custom_widget>()->custom_widget == last->$widget);
}
