#include "gt4r/app/page.h"

#include "gt4r/app/app.h"
#include <SDL3/SDL_render.h>

#include "platform/file_window.h"
#include "platform/ios_files.h"
#include "platform/music_folder.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <mutex>

namespace gt4r {

using gt3r::UiRect;
using Pointer = gt3r::PointerInput::Action;

namespace {

bool g_large_ui = false;
SDL_Renderer* g_ui_renderer = nullptr;
constexpr float kLargeTextScale = 1.25f;

void draw_text_scaled(SDL_Renderer* r, gt3r::Ui& ui, float x, float y, std::string_view text, gt3r::Color c, float scale) {
    if (r && scale > 1.01f) {
        float sx = 1.0f, sy = 1.0f;
        SDL_GetRenderScale(r, &sx, &sy);
        SDL_SetRenderScale(r, sx * scale, sy * scale);
        ui.text(x / scale, y / scale, text, c);
        SDL_SetRenderScale(r, sx, sy);
    } else {
        ui.text(x, y, text, c);
    }
}

void draw_text_right_scaled(SDL_Renderer* r, gt3r::Ui& ui, float right, float y, std::string_view text, gt3r::Color c, float scale) {
    if (r && scale > 1.01f) {
        float sx = 1.0f, sy = 1.0f;
        SDL_GetRenderScale(r, &sx, &sy);
        SDL_SetRenderScale(r, sx * scale, sy * scale);
        ui.text_right(right / scale, y / scale, text, c);
        SDL_SetRenderScale(r, sx, sy);
    } else {
        ui.text_right(right, y, text, c);
    }
}

} // namespace

bool large_ui(App& app) {
    const std::optional<std::string> v = app.config().get("ui", "large_menu");
    bool on = app.touch_ui();
    if (v) on = (*v == "on" || *v == "1" || *v == "true" || *v == "large");
    g_large_ui = on;
    g_ui_renderer = app.renderer();
    return on;
}

void set_large_ui(App& app, bool on) {
    app.config().set("ui", "large_menu", on ? "on" : "off");
    app.save_config();
    g_large_ui = on;
    g_ui_renderer = app.renderer();
}

void page_header(App& app, gt3r::Ui& ui, std::string_view title, std::string_view hint, std::string_view back) {
    const bool large = large_ui(app);
    const UiRect& S = ui.safe();
    const float bar_h = large ? 25.0f : 20.0f;
    ui.fill(0, 0, ui.width(), bar_h, gt3r::colors::kPanel);
    const float btn_h = large ? 21.0f : 16.0f;
    const float btn_w = std::max(large ? 92.0f : (app.touch_ui() ? 72.0f : 64.0f), ui.tab_width(back) * (large ? 1.18f : 1.0f));
    const UiRect b{S.x + 4, 2, btn_w, btn_h};
    float mx = 0, my = 0;
    ui.button(b, back, app.mouse_at(mx, my) && b.contains(mx, my), false);
    app.set_back_button(b);
    const float ts = large ? 1.20f : 1.0f;
    const float ty = large ? 6.5f : 6.0f;
    const float tx = b.right() + 10;
    draw_text_scaled(app.renderer(), ui, tx, ty, title, gt3r::colors::kAccent, ts);
    const float room = S.right() - 8 - (tx + gt3r::Ui::text_width(title) * ts + 16);
    if (room > 16) draw_text_right_scaled(app.renderer(), ui, S.right() - 8, ty, gt3r::Ui::elide(hint, room / ts), gt3r::colors::kDim, large ? 1.10f : 1.0f);
}

int ListScroll::keep(int selected, int count, int shown) {
    if (selected < first) first = selected;
    if (selected >= first + shown) first = selected - shown + 1;
    first = std::clamp(first, 0, std::max(0, count - shown));
    return first;
}

void ListScroll::turn(float wheel, int& selected, int count, int shown) {
    if (wheel == 0 || count <= 0) return;
    const int by = wheel > 0 ? -std::max(1, int(std::lround(wheel))) : std::max(1, int(std::lround(-wheel)));
    first = std::clamp(first + by, 0, std::max(0, count - shown));
    selected = std::clamp(selected, first, std::min(count, first + shown) - 1);
}

void RowPointer::rows(int list, int first, int count, float x, float y, float w, float h) {
    if (count > 0) areas_.push_back({{x, y, w, h * float(count)}, list, first, count});
}

void RowPointer::place(int list, int row, const UiRect& r) { areas_.push_back({r, list, row, 1}); }

std::vector<RowPointer::Hit> RowPointer::read(App& app) const {
    std::vector<Hit> out;
    for (const Pointer& a : app.pointer()) {
        if (a.kind != Pointer::Kind::Hover && a.kind != Pointer::Kind::Click) continue;
        for (auto it = areas_.rbegin(); it != areas_.rend(); ++it) {
            if (!it->r.contains(a.x, a.y)) continue;
            const int row = std::clamp(int((a.y - it->r.y) / (it->r.h / float(it->count))), 0, it->count - 1);
            out.push_back({it->list, it->first + row, a.kind == Pointer::Kind::Click});
            break;
        }
    }
    return out;
}

float RowPointer::wheel(App& app, int list) const {
    float turns = 0;
    DragScroll* drag = nullptr;
    for (auto& [l, d] : drags_)
        if (l == list) drag = &d;
    if (!drag) drag = &drags_.emplace_back(list, DragScroll{}).second;
    for (const Pointer& a : app.pointer()) {
        if (a.kind == Pointer::Kind::Drag || a.kind == Pointer::Kind::DragEnd) {
            const Area* from = nullptr; // (the rows the drag started on)
            for (const Area& area : areas_)
                if (!from && area.list == list && area.count > 1 && area.r.contains(a.sx, a.sy)) from = &area;
            turns += float(drag->feed(a, from != nullptr, from ? from->r.h / float(from->count) : 0));
            continue;
        }
        if (a.kind == Pointer::Kind::Wheel)
            for (const Area& area : areas_)
                if (area.list == list && area.r.contains(a.x, a.y)) {
                    turns += a.wheel;
                    break;
                }
    }
    return turns;
}

bool RowPointer::pick(App& app, int list, int& selected, int count) const {
    bool open = false;
    if (const float turns = wheel(app, list); turns != 0) selected -= turns > 0 ? std::max(1, int(std::lround(turns))) : std::min(-1, int(std::lround(turns)));
    for (const Hit& h : read(app))
        if (h.click && h.list == list) open = h.row == selected, selected = h.row;
    selected = std::clamp(selected, 0, std::max(0, count - 1));
    return open;
}

int RowPointer::over(App& app, int list) const {
    float x = 0, y = 0;
    if (!app.mouse_at(x, y)) return -1;
    for (const Area& a : areas_)
        if (a.list == list && a.r.contains(x, y)) return a.first + std::clamp(int((y - a.r.y) / (a.r.h / float(a.count))), 0, a.count - 1);
    return -1;
}

// --- rows ---

PageRow& PageRows::heading(std::string label) {
    PageRow r;
    r.kind = PageRow::Kind::Heading, r.label = std::move(label);
    return rows.emplace_back(std::move(r));
}

PageRow& PageRows::info(std::string label, std::string value) {
    PageRow r;
    r.label = std::move(label), r.value = std::move(value);
    return rows.emplace_back(std::move(r));
}

PageRow& PageRows::action(std::string label, std::string value, std::string hint, std::function<void()> press) {
    PageRow r;
    r.kind = PageRow::Kind::Action, r.label = std::move(label), r.value = std::move(value);
    r.press = std::move(press), r.press_hint = std::move(hint);
    return rows.emplace_back(std::move(r));
}

PageRow& PageRows::choice(std::string label, const std::vector<std::string>& names, size_t now, std::function<void(size_t)> set) {
    PageRow r;
    r.kind = PageRow::Kind::Choice, r.label = std::move(label);
    const size_t n = names.size();
    now = n ? std::min(now, n - 1) : 0;
    r.value = n ? names[now] : std::string();
    r.change = [n, now, set = std::move(set)](int d) {
        if (n > 1) set(size_t((long(now) + d + long(n)) % long(n)));
    };
    return rows.emplace_back(std::move(r));
}

PageRow& PageRows::pick(std::string label, const std::vector<std::pair<std::string, std::string>>& options, const std::string& now, std::function<void(const std::string&)> set) {
    std::vector<std::string> names, values;
    size_t at = 0;
    for (const auto& [value, name] : options) {
        if (value == now) at = names.size();
        names.push_back(name), values.push_back(value);
    }
    return choice(std::move(label), names, at, [values, set = std::move(set)](size_t i) { set(values[i]); });
}

PageRow& PageRows::slider(std::string label, float now, float lo, float hi, float step, const std::function<std::string(float)>& text, std::function<void(float)> set) {
    PageRow r;
    r.kind = PageRow::Kind::Slider, r.label = std::move(label), r.value = text(now);
    r.fraction = hi > lo ? std::clamp((now - lo) / (hi - lo), 0.0f, 1.0f) : 0.0f;
    const auto stepped = [lo, hi, step](float v) { return std::clamp(std::round(v / step) * step, lo, hi); };
    r.change = [now, step, stepped, set](int d) { set(stepped(now + float(d) * step)); };
    r.slide = [now, lo, hi, stepped, set](float f) {
        if (const float v = stepped(lo + (hi - lo) * std::clamp(f, 0.0f, 1.0f)); v != now) set(v);
    };
    return rows.emplace_back(std::move(r));
}

void PageRows::move(int d) {
    for (int i = selected + d; i >= 0 && i < int(rows.size()); i += d)
        if (rows[size_t(i)].selectable()) {
            selected = i;
            break;
        }
}

PageRows::Done PageRows::update(App& app) {
    large_ui_ = large_ui(app);
    renderer_ = app.renderer();
    Done done;
    const MenuInput& m = app.menu();
    const int count = int(rows.size());
    selected = std::min(selected, count - 1);
    if (selected < 0 || !rows[size_t(selected)].selectable()) {
        // The first row that takes anything, at or after the one that was selected.
        const int was = std::max(0, selected);
        selected = -1;
        for (int i = was; i < count && selected < 0; ++i)
            if (rows[size_t(i)].selectable()) selected = i;
        for (int i = std::min(was, count) - 1; i >= 0 && selected < 0; --i)
            if (rows[size_t(i)].selectable()) selected = i;
    }
    if (selected < 0) {
        done.above = m.vertical() < 0;
        return done;
    }
    const auto press = [&](PageRow& r) {
        if (r.press) r.press();
        else if (r.change) r.change(1);
        else return;
        done.changed = true;
    };
    // (A press rebuilds nothing until the next frame: one thing a frame.)
    if (const int v = m.vertical()) {
        const int before = selected;
        move(v);
        if (selected == before && v < 0) done.above = true;
        scroll.keep(selected, count, shown_);
        // (the headings over the first row that can be selected show too)
        bool first = true;
        for (int i = 0; i < selected; ++i) first = first && !rows[size_t(i)].selectable();
        if (first) scroll.first = 0;
    } else if (PageRow& r = rows[size_t(selected)]; r.change && m.horizontal()) {
        r.change(m.horizontal()), done.changed = true;
    } else if (m.pressed(gt3r::PadButton::Cross)) {
        press(r);
    } else if (m.pressed(gt3r::PadButton::Square) && r.other) {
        r.other(), done.changed = true;
    }
    if (done.changed || done.above) return done;
    for (const Pointer& a : app.pointer()) {
        if (a.kind == Pointer::Kind::Wheel) {
            if (!area_.contains(a.x, a.y)) continue;
            const int most = std::max(0, count - shown_);
            scroll.first = std::clamp(scroll.first - int(std::lround(a.wheel > 0 ? std::max(1.0f, a.wheel) : std::min(-1.0f, a.wheel))), 0, most);
            continue;
        }
        if ((a.kind == Pointer::Kind::Drag || a.kind == Pointer::Kind::DragEnd) && dragging_ < 0) {
            // (a drag that did not start on a slider scrolls the rows)
            bool slider = false;
            if (!drag_.active())
                for (const Place& p : places_)
                    slider = slider || (rows[size_t(p.row)].slide && p.track.w > 0 && UiRect{p.track.x - 8, p.r.y, p.track.w + 16, p.r.h}.contains(a.sx, a.sy));
            if (drag_.active() || !slider) {
                if (const int by = drag_.feed(a, area_, row_height())) scroll.first = std::clamp(scroll.first - by, 0, std::max(0, count - shown_));
                continue;
            }
        }
        if (a.kind == Pointer::Kind::DragEnd) dragging_ = -1;
        if (a.kind == Pointer::Kind::Drag) {
            if (dragging_ < 0)
                for (const Place& p : places_)
                    if (rows[size_t(p.row)].slide && p.track.w > 0 && UiRect{p.track.x - 8, p.r.y, p.track.w + 16, p.r.h}.contains(a.sx, a.sy)) dragging_ = selected = p.row;
            if (dragging_ >= 0 && dragging_ < count)
                for (const Place& p : places_)
                    if (p.row == dragging_ && rows[size_t(p.row)].slide) rows[size_t(p.row)].slide((a.x - p.track.x) / p.track.w), done.changed = true;
            if (done.changed) return done;
            continue;
        }
        if (a.kind != Pointer::Kind::Hover && a.kind != Pointer::Kind::Click) continue;
        for (const Place& p : places_) {
            if (p.row >= count || !p.r.contains(a.x, a.y) || !rows[size_t(p.row)].selectable()) continue;
            selected = p.row;
            if (a.kind == Pointer::Kind::Hover) break;
            PageRow& r = rows[size_t(p.row)];
            if (r.slide) {
                if (UiRect{p.track.x - 8, p.r.y, p.track.w + 16, p.r.h}.contains(a.x, a.y)) r.slide((a.x - p.track.x) / p.track.w), done.changed = true;
            } else if (r.change && p.back.contains(a.x, a.y)) r.change(-1), done.changed = true;
            else if (r.change && p.forward.contains(a.x, a.y)) r.change(1), done.changed = true;
            else press(r);
            return done;
        }
    }
    return done;
}

void PageRows::render(Ui& ui, const UiRect& area, bool focused) {
    if (!renderer_) {
        large_ui_ = g_large_ui;
        renderer_ = g_ui_renderer;
    }
    const bool large = large_ui_;
    const float row_h = row_height();
    const float ts = large ? kLargeTextScale : 1.0f;
    area_ = area;
    shown_ = std::max(1, int(area.h / row_h));
    places_.clear();
    const int count = int(rows.size());
    scroll.first = std::clamp(scroll.first, 0, std::max(0, count - shown_));
    for (int i = scroll.first; i < std::min(count, scroll.first + shown_); ++i) {
        const PageRow& r = rows[size_t(i)];
        const float y = area.y + float(i - scroll.first) * row_h;
        if (r.kind == PageRow::Kind::Heading) {
            draw_text_scaled(renderer_, ui, area.x + 2, y + (large ? 7.0f : 4.0f), r.label, colors::kAccent, ts);
            continue;
        }
        const bool on = focused && i == selected;
        const UiRect box{area.x, y, area.w - (large ? 8.0f : 6.0f), row_h - (large ? 3.0f : 2.0f)};
        if (r.kind != PageRow::Kind::Info) ui.fill_round(box.x, box.y, box.w, box.h, large ? 4 : 3, on ? colors::kHighlight : colors::kPanel);
        const Color c = on || (r.kind == PageRow::Kind::Info && !r.value.empty()) ? colors::kText : colors::kDim;
        const float ty = large ? (box.y + std::max(2.0f, (box.h - 9.0f * ts) * 0.5f)) : (y + 3.0f);
        Place p{box, {}, {}, {}, i};
        float right = box.right() - (large ? 6.0f : 8.0f);
        const bool show_arrows = r.kind == PageRow::Kind::Choice && r.enabled && (large || on);
        if (show_arrows) {
            if (large) {
                const float bw = 26.0f;
                const UiRect fb{box.right() - bw - 2.0f, box.y + 1.0f, bw, box.h - 2.0f};
                ui.fill_round(fb.x, fb.y, fb.w, fb.h, 3, on ? Color{255, 255, 255, 34} : Color{255, 255, 255, 18});
                const float aw = Ui::text_width(">") * ts;
                draw_text_scaled(renderer_, ui, fb.x + (fb.w - aw) * 0.5f, ty, ">", colors::kAccent, ts);
                p.forward = {fb.x - 2.0f, box.y, box.right() - (fb.x - 2.0f), box.h};
                right = fb.x - 6.0f;
            } else {
                ui.text_right(right, y + 3, ">", colors::kAccent);
                p.forward = {right - 12, y, box.right() - right + 12, box.h};
                right -= 10;
            }
        }
        const float label_w = Ui::text_width(r.label) * ts;
        float room = std::max(40.0f, right - box.x - 10 - label_w - (large && show_arrows ? 44.0f : 24.0f));
        if (r.kind == PageRow::Kind::Slider) {
            const float w = large ? 150.0f : 120.0f;
            p.track = {right - w, y, w, box.h};
            ui.slider(p.track.x, box.y + box.h / 2, w, r.fraction, on, r.enabled);
            right -= w + 12, room = std::max(40.0f, room - w - 12);
        }
        const std::string value = Ui::elide(r.value, room / ts);
        draw_text_right_scaled(renderer_, ui, right, ty, value, r.bad ? colors::kBad : r.enabled ? c : colors::kDim, ts);
        float left = right - Ui::text_width(value) * ts;
        if (show_arrows) {
            if (large) {
                const float bw = 26.0f;
                const UiRect bb{left - bw - 6.0f, box.y + 1.0f, bw, box.h - 2.0f};
                ui.fill_round(bb.x, bb.y, bb.w, bb.h, 3, on ? Color{255, 255, 255, 34} : Color{255, 255, 255, 18});
                const float aw = Ui::text_width("<") * ts;
                draw_text_scaled(renderer_, ui, bb.x + (bb.w - aw) * 0.5f, ty, "<", colors::kAccent, ts);
                p.back = {bb.x - 2.0f, box.y, bw + 6.0f, box.h};
                left = bb.x - 6.0f;
            } else {
                ui.text_right(left - 5, y + 3, "<", colors::kAccent);
                p.back = {left - 18, y, 18, box.h};
                left -= 16;
            }
        }
        draw_text_scaled(renderer_, ui, box.x + 10, ty, r.label, r.enabled ? c : colors::kDim, ts);
        if (!r.tag.empty()) ui.tag(std::max(box.x + 20 + label_w, left - 14 - Ui::text_width(r.tag) - 6), ty, r.tag, colors::kAccent);
        places_.push_back(p);
    }
    ui.scrollbar(area, float(count) * row_h, float(scroll.first) * row_h);
}

std::string PageRows::hint() const {
    if (selected < 0 || selected >= int(rows.size())) return {};
    const PageRow& r = rows[size_t(selected)];
    std::string out;
    if (r.change) out = r.slide ? "{Left/Right}: adjust" : "{Left/Right}: change";
    if (r.press && !r.press_hint.empty()) out += (out.empty() ? "" : "  ") + ("{Cross}: " + r.press_hint);
    if (r.other && !r.other_hint.empty()) out += (out.empty() ? "" : "  ") + ("{Square}: " + r.other_hint);
    return out;
}

// --- a question ---

void PageQuestion::ask(std::string title, std::vector<std::string> lines, std::string yes, std::string no,
                       std::function<void()> on_yes, std::function<void()> on_no) {
    open_ = true, on_yes_button_ = false;
    title_ = std::move(title), lines_ = std::move(lines), yes_ = std::move(yes), no_ = std::move(no);
    yes_action_ = std::move(on_yes), no_action_ = std::move(on_no);
    yes_r_ = no_r_ = {};
}

void PageQuestion::update(App& app) {
    const MenuInput& m = app.menu();
    int answer = 0; // 1 yes, -1 no, -2 cancel
    if (m.horizontal() || m.vertical()) on_yes_button_ = !on_yes_button_;
    if (m.pressed(gt3r::PadButton::Cross)) answer = on_yes_button_ ? 1 : -1;
    if (m.pressed(gt3r::PadButton::Triangle) || m.pressed(gt3r::PadButton::Circle)) answer = -2;
    for (const Pointer& a : app.pointer()) {
        if (a.kind == Pointer::Kind::Hover) on_yes_button_ = yes_r_.contains(a.x, a.y) || (on_yes_button_ && !no_r_.contains(a.x, a.y));
        if (a.kind == Pointer::Kind::Click) answer = yes_r_.contains(a.x, a.y) ? 1 : no_r_.contains(a.x, a.y) ? -1 : answer;
    }
    if (!answer) return;
    open_ = false;
    auto yes = std::move(yes_action_), no = std::move(no_action_);
    if (answer == 1 && yes) yes();
    if (answer == -1 && no) no();
}

void PageQuestion::render(Ui& ui) {
    const float w = 380, h = 70 + 12 * float(lines_.size()), x = (ui.width() - w) / 2, y = (ui.height() - h) / 2;
    ui.fill(0, 0, ui.width(), ui.height(), Color{0, 0, 0, 170});
    ui.fill_round(x, y, w, h, 6, colors::kPanel);
    ui.frame_round(x, y, w, h, 6, 1, colors::kOutline);
    ui.text(x + 16, y + 14, Ui::clip(title_, w - 32), colors::kAccent);
    for (size_t i = 0; i < lines_.size(); ++i) ui.text(x + 16, y + 32 + 12 * float(i), Ui::clip(lines_[i], w - 32), colors::kText);
    yes_r_ = {x + w - 16 - 110, y + h - 28, 110, 18}, no_r_ = {x + w - 16 - 110 - 8 - 110, y + h - 28, 110, 18};
    ui.button(no_r_, no_, !on_yes_button_, false);
    ui.button(yes_r_, yes_, on_yes_button_, false);
}

// --- the system's windows ---

struct FileWindow::Slot {
    std::mutex lock;
    bool answered = false;
    std::string path, error;
};

namespace {

// SDL's window or the game's own browser (the engine's platform/file_window.h). (The window may answer from another thread and
// after the page is gone: the answer holds its own reference.)
template <class Slot>
void show(App& app, const std::shared_ptr<Slot>& slot, gt3r::platform::FileWindowRequest::Kind kind, const SDL_DialogFileFilter* filters,
          int count, const std::string& name = {}) {
    gt3r::platform::FileWindowRequest request;
    request.kind = kind, request.name = name;
    request.extensions = gt3r::platform::filter_extensions(filters, count);
    gt3r::platform::show_file_window(app.window(), request, filters, count, [slot](std::string path, std::string error) {
        const std::lock_guard<std::mutex> lock(slot->lock);
        slot->path = std::move(path), slot->error = std::move(error), slot->answered = true;
    });
}

} // namespace

// A scripted run (and GT4R_DIALOG) answers by itself: no window opens over whoever is at the machine.
bool FileWindow::scripted(App& app) {
    slot_ = std::make_shared<Slot>();
    const char* path = std::getenv("GT4R_DIALOG");
    if (gt3r::platform::game_file_browser_first() || (!path && !app.scripted())) return false; // (GT4R_DIALOG=browser: the game's)
    slot_->path = path ? path : "", slot_->answered = true;
    return true;
}

#if defined(SDL_PLATFORM_IOS)
// iOS: the Files app's pickers (SDL has none there), the file or folder read where it is; a file to write goes into the data
// folder's exports (the Files app shows it there).
namespace {
template <class Slot> std::function<void(std::string)> answer_slot(const std::shared_ptr<Slot>& slot) {
    return [slot](std::string path) {
        const std::lock_guard<std::mutex> lock(slot->lock);
        slot->path = std::move(path), slot->answered = true;
    };
}
} // namespace
#endif

void FileWindow::open_file(App& app, const SDL_DialogFileFilter* filters, int count) {
    if (slot_ || scripted(app)) return;
#if defined(SDL_PLATFORM_IOS)
    if (gt3r::platform::show_document_picker(app.window(), filters, count, answer_slot(slot_))) return;
#endif
    show(app, slot_, gt3r::platform::FileWindowRequest::Kind::OpenFile, filters, count);
}

void FileWindow::open_folder(App& app) {
    if (slot_ || scripted(app)) return;
#if defined(SDL_PLATFORM_IOS)
    if (gt3r::platform::show_folder_picker(app.window(), answer_slot(slot_))) return;
#elif defined(SDL_PLATFORM_ANDROID)
    // (Any folder the picker offers, kept: FolderUse::Saves.)
    if (!gt3r::platform::start_folder_pick(app.window(), "", gt3r::platform::FolderUse::Saves))
        slot_->error = "A folder picker could not be shown", slot_->answered = true;
    else folder_pick_ = true;
    return;
#endif
    show(app, slot_, gt3r::platform::FileWindowRequest::Kind::OpenFolder, nullptr, 0);
}

void FileWindow::save_file(App& app, const SDL_DialogFileFilter* filters, int count, const std::string& name) {
    if (slot_ || scripted(app)) return;
#if defined(SDL_PLATFORM_IOS)
    const std::string dir = app.data_dir() + "exports/";
    SDL_CreateDirectory(dir.c_str());
    slot_->path = dir + name, slot_->answered = true;
    return;
#endif
    show(app, slot_, gt3r::platform::FileWindowRequest::Kind::SaveFile, filters, count, name);
}

bool FileWindow::take(std::string& path, std::string& error) {
    if (!slot_) return false;
    if (folder_pick_) {
        const std::optional<gt3r::platform::FolderAnswer> answer = gt3r::platform::take_folder_pick();
        if (!answer) return false;
        folder_pick_ = false;
        using Kind = gt3r::platform::FolderAnswer::Kind;
        const std::lock_guard<std::mutex> lock(slot_->lock);
        if (answer->kind == Kind::Picked) slot_->path = answer->path;
        else if (answer->kind == Kind::NotKept) slot_->error = "That folder's app doesn't let the game keep using it: choose another";
        else if (answer->kind != Kind::Cancelled) slot_->error = "A folder picker could not be shown";
        slot_->answered = true;
    }
    {
        const std::lock_guard<std::mutex> lock(slot_->lock);
        if (!slot_->answered) return false;
        path = slot_->path, error = slot_->error;
    }
    slot_.reset();
    return true;
}

} // namespace gt4r
