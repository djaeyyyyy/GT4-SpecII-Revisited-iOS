// The boxes' packing as the program runs it every picture (docs/formats/menu.md "Boxes"): the
// size request bottom up (part of a composite's update, slot 96), the allocation top down (part
// of its draw, slot 97). A widget takes part in its box's packing when it is no face (`is_face`
// 0; the face classes are faces), is visible and its `packing` equals the box's. Four kinds of
// box place their children: HBox / VBox in a line (mDBox), FBox each by itself in the box (also a
// page, a ScaleBar, an OptionMenu, a SliderBar), MBox in a grid of `column` columns; any other
// composite only gives each child the size it asks for. Faces keep their rectangle as fractions
// of their parent's, so they follow a box that grows.

#include "gt4r/menu/runtime_internal.h"

#include <algorithm>
#include <functional>
#include <map>
#include <vector>

namespace gt4r::menu {

using script::Value;

namespace {

enum class BoxKind { None, Line, Free, Grid };

BoxKind kind_of(const LiveWidget& w) {
    if (w.is("HBox") || w.is("VBox")) return BoxKind::Line;
    if (w.is("FBox") || w.is("RootWindow") || w.is("ScaleBar") || w.is("OptionMenu") || w.is("SliderBar")) return BoxKind::Free;
    if (w.is("MBox")) return BoxKind::Grid;
    return BoxKind::None;
}

bool packing(const LiveWidget& w) { return w.data.number("packing") != 0; }
bool takes_part(const LiveWidget& box, const LiveWidget& c) { return !is_face(c) && c.visible() && packing(box) == packing(c); }
float num(const LiveWidget& w, const char* name, float fallback = 0) { return w.data.has(name) ? w.data.number(name) : fallback; }
bool flag(const LiveWidget& w, const char* a, const char* b) { return num(w, a) != 0 || num(w, b) != 0; }

struct Box {
    float x = 0, y = 0, w = 0, h = 0;
};
// A widget's rectangle; without one, the prototype's size (the disc's
// script/Prototypes.mwidget: a page 640 x 480, a window 128 x 128).
Box rect_of(const LiveWidget& w) {
    if (const std::optional<Rect> g = w.data.rect("geometry")) return {g->x, g->y, g->w, g->h};
    if (w.is("RootWindow") || w.is("Project")) return {0, 0, 640, 480};
    if (w.is("ColorWindow")) return {0, 0, 100, 100};
    return is_face(w) ? Box{} : Box{0, 0, 128, 128};
}
void put(LiveWidget& w, const Box& b) {
    const std::optional<Rect> g = w.data.rect("geometry");
    if (g && g->x == b.x && g->y == b.y && g->w == b.w && g->h == b.h) return;
    w.set_property("x", Value::number(b.x)), w.set_property("y", Value::number(b.y));
    w.set_property("w", Value::number(b.w)), w.set_property("h", Value::number(b.h));
}

// A face follows its parent's size: its rectangle scales when the parent's changes (the
// program keeps it as fractions of the parent, 0x268478, and multiplies them by the parent's
// size whenever the rectangle is read, 0x25B578).
void follow(LiveWidget& c, const LiveWidget& parent) {
    if (!is_face(c) || !c.data.rect("geometry") || c.pack.placed[0] >= 0) return; // (or its box gives it its size: OnlinePacker)
    const Box pb = rect_of(parent);
    if (!c.data.has("pack_pw")) {
        c.set_property("pack_pw", Value::number(pb.w)), c.set_property("pack_ph", Value::number(pb.h));
        return;
    }
    const float ow = c.data.number("pack_pw"), oh = c.data.number("pack_ph");
    if (ow == pb.w && oh == pb.h) return;
    Box b = rect_of(c);
    if (ow > 0) b.x *= pb.w / ow, b.w *= pb.w / ow;
    if (oh > 0) b.y *= pb.h / oh, b.h *= pb.h / oh;
    put(c, b);
    c.set_property("pack_pw", Value::number(pb.w)), c.set_property("pack_ph", Value::number(pb.h));
}

struct Pads {
    float l, r, t, b;
};
// `border_width` sets both pads of its axis; a `pad_*` its own side.
Pads pads_of(const LiveWidget& w) {
    const float bw = num(w, "border_width"), bh = num(w, "border_height");
    return {num(w, "pad_left", bw), num(w, "pad_right", bw), num(w, "pad_top", bh), num(w, "pad_bottom", bh)};
}

struct Packer {
    std::map<const LiveWidget*, Box> request; // a widget's asked size (its +0x4C, +0x50)
    struct LineInfo {
        int count = 0, expanding = 0;
    };
    std::map<const LiveWidget*, LineInfo> lines;

    // What a child asks of its box (0x263B80): its size, or with `packing` its request on the
    // axes it allocates (`pack_allocate_x/y`, on by default), at least its minimum.
    Box asked(const LiveWidget& c) {
        Box b = rect_of(c);
        if (packing(c)) {
            const Box r = request[&c];
            if (num(c, "pack_allocate_x", 1) != 0) b.w = r.w;
            if (num(c, "pack_allocate_y", 1) != 0) b.h = r.h;
            b.w = std::max(b.w, num(c, "minimum_width")), b.h = std::max(b.h, num(c, "minimum_height"));
        }
        return b;
    }

    // The size request, bottom up.
    void update(LiveWidget& w) {
        if (w.is("TextFace")) {
            float tw = 0, th = 0;
            if (text_measure().measure) text_measure().measure(w, tw, th);
            request[&w] = {0, 0, tw, th};
            return;
        }
        if (w.children.empty() || !w.visible()) return;
        for (const auto& c : w.children) update(*c);
        const BoxKind k = kind_of(w);
        if (k == BoxKind::None) return;
        const Pads p = pads_of(w);
        Box& r = request[&w];
        if (k == BoxKind::Line) {
            const bool across = w.is("HBox");
            float along = 0, side = 0;
            LineInfo& li = lines[&w];
            li = {};
            for (const auto& c : w.children) {
                if (!takes_part(w, *c)) continue;
                const Box a = asked(*c);
                if (li.count) along += num(w, "spacing");
                along += across ? a.w : a.h, side = std::max(side, across ? a.h : a.w);
                li.expanding += across ? flag(*c, "pack_expand_x", "x_expand") : flag(*c, "pack_expand_y", "y_expand");
                ++li.count;
            }
            if (across) r.w = along + p.l + p.r, r.h = side + p.t + p.b;
            else r.w = side + p.l + p.r, r.h = along + p.t + p.b;
        } else if (k == BoxKind::Free) {
            float mw = 0, mh = 0;
            for (const auto& c : w.children)
                if (takes_part(w, *c)) {
                    const Box a = asked(*c);
                    mw = std::max(mw, a.w), mh = std::max(mh, a.h);
                }
            r.w = mw + p.l + p.r, r.h = mh + p.t + p.b;
        } else {
            const int columns = int(num(w, "column", 2));
            const float cs = num(w, "column_spacing"), rs = num(w, "row_spacing");
            int n = 0, rows = 0;
            float row_w = 0, row_h = 0, max_w = 0, total_h = 0;
            for (const auto& c : w.children) {
                if (!takes_part(w, *c)) continue;
                const Box a = asked(*c);
                if (n > 0) row_w += cs;
                row_w += a.w, row_h = std::max(row_h, a.h), ++n;
                if (n == columns) {
                    max_w = std::max(max_w, row_w);
                    if (rows > 0) total_h += rs;
                    total_h += row_h, n = 0, row_h = row_w = 0, ++rows;
                }
            }
            if (n > 0) {
                max_w = std::max(max_w, row_w);
                if (rows > 0) total_h += rs;
                total_h += row_h;
            }
            r.w = max_w + p.l + p.r, r.h = total_h + p.t + p.b;
        }
    }

    // A child takes the size it asks for (0x263C40).
    void to_request(LiveWidget& c) {
        if (is_face(c) || !c.visible() || !packing(c)) return;
        Box b = rect_of(c);
        const Box a = asked(c);
        b.w = a.w, b.h = a.h;
        put(c, b);
    }

    void child_draw(LiveWidget& c, const LiveWidget& parent) {
        follow(c, parent);
        draw(c);
    }

    // The allocation, top down.
    void draw(LiveWidget& w) {
        if (!w.visible()) return;
        const BoxKind k = kind_of(w);
        const Box self = rect_of(w), r = request[&w];
        const Pads p = pads_of(w);
        if (k == BoxKind::Line) {
            const bool across = w.is("HBox");
            const float ps = across ? p.l : p.t, pe = across ? p.r : p.b, cs = across ? p.t : p.l, ce = across ? p.b : p.r;
            const LineInfo li = lines[&w];
            const float extra = li.expanding > 0 ? ((across ? self.w : self.h) - (across ? r.w : r.h)) / float(li.expanding) : 0.0f;
            const float room = (across ? self.h : self.w) - (cs + ce), gap = li.count >= 2 ? num(w, "spacing") : 0.0f;
            float front = ps, back = (across ? self.w : self.h) - pe;
            for (const auto& cp : w.children) {
                LiveWidget& c = *cp;
                to_request(c);
                if (takes_part(w, c)) {
                    const Box cb = rect_of(c);
                    float cm = across ? cb.w : cb.h, cc = across ? cb.h : cb.w, om = 0, oc = 0;
                    float slot = cm;
                    const bool ex_along = across ? flag(c, "pack_expand_x", "x_expand") : flag(c, "pack_expand_y", "y_expand");
                    const bool fill_along = across ? flag(c, "pack_fill_x", "x_fill") : flag(c, "pack_fill_y", "y_fill");
                    const bool ex_cross = across ? flag(c, "pack_expand_y", "y_expand") : flag(c, "pack_expand_x", "x_expand");
                    const bool fill_cross = across ? flag(c, "pack_fill_y", "y_fill") : flag(c, "pack_fill_x", "x_fill");
                    if (ex_along) {
                        slot = cm + extra;
                        if (fill_along) cm += extra;
                        else om = extra * 0.5f;
                    }
                    if (ex_cross) {
                        if (fill_cross) cc = room;
                        else oc = (room - cc) * 0.5f;
                    }
                    float pos;
                    if (num(c, "pack_end") != 0 || num(c, "pack_reverse") != 0) pos = back - slot + om, back -= slot + gap;
                    else pos = front + om, front += slot + gap;
                    if (across) put(c, {pos, cs + oc, std::max(cm, 0.0f), std::max(cc, 0.0f)});
                    else put(c, {cs + oc, pos, std::max(cc, 0.0f), std::max(cm, 0.0f)});
                }
                child_draw(c, w);
            }
        } else if (k == BoxKind::Free) {
            const float ew = self.w - r.w, eh = self.h - r.h;
            for (const auto& cp : w.children) {
                LiveWidget& c = *cp;
                to_request(c);
                if (takes_part(w, c)) {
                    Box b = rect_of(c);
                    float ox = 0, oy = 0;
                    if (flag(c, "pack_expand_x", "x_expand")) {
                        b.x = p.l;
                        if (flag(c, "pack_fill_x", "x_fill")) b.w += ew;
                        else ox = ew * 0.5f;
                    }
                    if (flag(c, "pack_expand_y", "y_expand")) {
                        b.y = p.t;
                        if (flag(c, "pack_fill_y", "y_fill")) b.h += eh;
                        else oy = eh * 0.5f;
                    }
                    put(c, {b.x + ox, b.y + oy, std::max(b.w, 0.0f), std::max(b.h, 0.0f)});
                }
                child_draw(c, w);
            }
        } else if (k == BoxKind::Grid) {
            const int columns = int(num(w, "column", 2));
            std::map<int, float> col_w, row_h;
            std::map<int, bool> col_ex, row_ex;
            int col = 0, row = 0;
            row_h[0] = 0;
            for (const auto& cp : w.children) {
                LiveWidget& c = *cp;
                if (!takes_part(w, c)) continue;
                if (col == columns) ++row, row_h[row] = 0, col = 0;
                if (row == 0) col_w[col] = 0, col_ex[col] = false;
                const Box a = asked(c);
                col_w[col] = std::max(col_w[col], a.w), row_h[row] = std::max(row_h[row], a.h);
                if (flag(c, "pack_expand_x", "x_expand")) col_ex[col] = true;
                if (flag(c, "pack_expand_y", "y_expand")) row_ex[row] = true;
                ++col;
            }
            const int rows = col == columns ? row + 1 : row; // as the program counts them
            int ncex = 0, nrex = 0;
            for (int i = 0; i < col; ++i) ncex += col_ex[i];
            for (int i = 0; i < rows; ++i) nrex += row_ex[i];
            const float ew = ncex > 0 ? (self.w - r.w) / float(ncex) : 0.0f, eh = nrex > 0 ? (self.h - r.h) / float(nrex) : 0.0f;
            const float cgap = col >= 2 ? num(w, "column_spacing") : 0.0f, rgap = rows >= 2 ? num(w, "row_spacing") : 0.0f;
            float y = p.t, front = p.l, back = self.w - p.r;
            col = 0, row = 0;
            for (const auto& cp : w.children) {
                LiveWidget& c = *cp;
                to_request(c);
                if (takes_part(w, c)) {
                    const Box cb = rect_of(c);
                    float cw = cb.w, ch = cb.h, cellw = col_w[col], cellh = row_h[row], ox = 0, oy = 0;
                    if (col_ex[col]) {
                        cellw += ew;
                        if (flag(c, "pack_fill_x", "x_fill")) cw = cellw;
                        else ox = (cellw - cw) * 0.5f;
                    }
                    if (row_ex[row]) {
                        cellh += eh;
                        if (flag(c, "pack_fill_y", "y_fill")) ch = cellh;
                        else oy = (cellh - ch) * 0.5f;
                    }
                    float x;
                    if (num(c, "pack_end") != 0 || num(c, "pack_reverse") != 0) x = back - cellw + ox, back -= cellw + cgap;
                    else x = front + ox, front += cellw + cgap;
                    put(c, {x, y + oy, std::max(cw, 0.0f), std::max(ch, 0.0f)});
                    if (++col == columns) back = self.w - p.r, y += cellh + rgap, col = 0, front = p.l, ++row;
                }
                child_draw(c, w);
            }
        } else {
            for (const auto& cp : w.children) {
                to_request(*cp);
                child_draw(*cp, w);
            }
        }
    }
};

// GT4 Online's packing, which Spec II's program has in place of the above (its page files carry none of retail's `packing`).
// A box packs when its own `pack_children` is set, and a child takes part when its own `packable` is; a script's `packing`
// sets both (0x3D5740). The box classes start with both set (0x3578B8), pages, scroll windows and plain composites with
// neither. docs/formats/menu.md "GT4 Online's boxes" has the rest.
struct OnlinePacker {
    enum Type { None, Center, Near, Far, Fill }; // pack_type_x / pack_type_y
    enum Side { Top, Left, Right, Bottom };      // pack_side
    struct Size {
        float v[2];
    };

    static bool box_class(const LiveWidget& w) {
        return w.is("HBox") || w.is("VBox") || w.is("FBox") || w.is("MBox") || alone(w);
    }
    static bool alone(const LiveWidget& w) { return w.is("SBox") || w.is("ScaleBar") || w.is("OptionMenu") || w.is("SliderBar"); }
    static bool line(const LiveWidget& w) { return w.is("HBox") || w.is("VBox"); }
    static bool dock(const LiveWidget& w) { return w.is("FBox") || w.is("RootWindow") || w.is("ScrollWindow"); }
    static bool packs(const LiveWidget& w) { return num(w, "pack_children", box_class(w)) != 0 && w.is_composite(); }
    static bool packable(const LiveWidget& w) { return num(w, "packable", box_class(w)) != 0; }
    // The menus' and the bars' pop-ups are put by their own classes.
    static bool own_popup(const LiveWidget& box, const LiveWidget& c) { return alone(box) && !box.is("SBox") && c.name == "popup"; }
    static std::vector<LiveWidget*> parts(const LiveWidget& box) {
        std::vector<LiveWidget*> out;
        if (packs(box))
            for (const auto& c : box.children)
                if (packable(*c) && c->visible() && !own_popup(box, *c)) out.push_back(c.get());
        return out;
    }

    static int type(const LiveWidget& w, int axis) {
        static const char* const names[2][5] = {{"pack_type_x", "pack_expand_x", "x_expand", "pack_fill_x", "x_fill"},
                                                {"pack_type_y", "pack_expand_y", "y_expand", "pack_fill_y", "y_fill"}};
        const auto& n = names[axis];
        if (w.data.has(n[0])) return int(w.data.number(n[0]));
        return !flag(w, n[1], n[2]) ? None : flag(w, n[3], n[4]) ? Fill : Center; // (our own option menus' rows have the older names)
    }
    static float align(int type) { return type == Near ? 0.0f : type == Far ? 1.0f : 0.5f; }
    static int side(const LiveWidget& w) { return int(num(w, "pack_side")); }
    // The margin around a child, and a box's own inside its edges: left, right, top, bottom.
    static Pads margin(const LiveWidget& w) { return {num(w, "pack_pad_left"), num(w, "pack_pad_right"), num(w, "pack_pad_top"), num(w, "pack_pad_bottom")}; }
    static Pads inner(const LiveWidget& w) {
        const Pads p = pads_of(w);
        return {num(w, "inner_pad_left", p.l), num(w, "inner_pad_right", p.r), num(w, "inner_pad_top", p.t), num(w, "inner_pad_bottom", p.b)};
    }
    static float front(const Pads& p, int axis) { return axis ? p.t : p.l; }
    static float back(const Pads& p, int axis) { return axis ? p.b : p.r; }

    // The size a child asks for (0x3CE288): the one it was given by its file or a script, at least what its own children
    // need; its present one on an axis it lets no box size (`pack_allocate_w/h` 0).
    static Size asked(LiveWidget& c) {
        const Box b = rect_of(c);
        const float now[2] = {b.w, b.h};
        Size s{};
        for (int i = 0; i < 2; ++i) {
            if (now[i] != c.pack.placed[i]) c.pack.natural[i] = c.pack.placed[i] = now[i]; // (set since it was placed)
            s.v[i] = num(c, i ? "pack_allocate_h" : "pack_allocate_w", 1) != 0 ? std::max(c.pack.natural[i], c.pack.request[i]) : now[i];
        }
        return s;
    }
    static Size outer(LiveWidget& c) {
        Size s = asked(c);
        const Pads m = margin(c);
        s.v[0] += m.l + m.r, s.v[1] += m.t + m.b;
        return s;
    }
    static void place(LiveWidget& c, const Box& b) {
        Box now = rect_of(c);
        if (num(c, "pack_allocate_x", 1) != 0) now.x = b.x;
        if (num(c, "pack_allocate_y", 1) != 0) now.y = b.y;
        if (num(c, "pack_allocate_w", 1) != 0) now.w = std::max(b.w, 0.0f);
        if (num(c, "pack_allocate_h", 1) != 0) now.h = std::max(b.h, 0.0f);
        put(c, now);
        c.pack.placed[0] = now.w, c.pack.placed[1] = now.h;
    }

    // The size request, bottom up.
    static void update(LiveWidget& w) {
        if (w.is("TextFace") && packable(w)) {
            float tw = 0, th = 0; // (0x3BA230; a text of several lines fills what it is given)
            if (text_measure().measure && !(w.data.number("multiline") != 0 && type(w, 0) == Fill)) text_measure().measure(w, tw, th);
            w.pack.request[0] = tw, w.pack.request[1] = th;
            return;
        }
        if (w.children.empty() || !w.visible()) return;
        for (const auto& c : w.children) update(*c);
        const std::vector<LiveWidget*> cs = parts(w);
        if (cs.empty()) return;
        float r[2] = {0, 0};
        if (line(w)) { // (0x453EC8)
            const int m = w.is("VBox");
            float most = 0;
            for (LiveWidget* c : cs) {
                const Size o = outer(*c);
                r[m] += o.v[m], most = std::max(most, o.v[m]), r[1 - m] = std::max(r[1 - m], o.v[1 - m]);
            }
            if (num(w, "homogeneous") != 0) r[m] = most * float(cs.size());
            r[m] += num(w, "spacing") * float(cs.size() - 1);
        } else if (dock(w)) { // (0x3F7018)
            float at[2] = {0, 0}, end[2] = {0, 0};
            for (LiveWidget* c : cs) {
                const Size o = outer(*c);
                const int s = side(*c);
                for (int i = 0; i < 2; ++i) {
                    if (s == (i ? Bottom : Right)) {
                        float from = end[i] - o.v[i];
                        if (from < at[i]) r[i] += at[i] - from, from = at[i];
                        end[i] = from;
                    } else {
                        const float to = at[i] + o.v[i];
                        if (end[i] < to) r[i] += to - end[i], end[i] = to;
                        if (s == (i ? Top : Left)) at[i] = to;
                    }
                }
            }
        } else if (alone(w)) { // (0x438DF8)
            for (LiveWidget* c : cs) {
                const Size o = outer(*c);
                r[0] = std::max(r[0], o.v[0]), r[1] = std::max(r[1], o.v[1]);
            }
        } else if (w.is("MBox")) {
            const Cells g = cells(w, cs);
            for (const float v : g.size[0]) r[0] += v;
            for (const float v : g.size[1]) r[1] += v;
            r[0] += num(w, "column_spacing") * float(g.size[0].size() - 1), r[1] += num(w, "row_spacing") * float(g.size[1].size() - 1);
        } else {
            return;
        }
        const Pads p = inner(w);
        w.pack.request[0] = r[0] + p.l + p.r, w.pack.request[1] = r[1] + p.t + p.b;
    }

    // The allocation, top down. The program places a box's children when something they are placed by changed, not every
    // picture, so a child a script moves stays where it was put.
    static void draw(LiveWidget& w) {
        if (!w.visible()) return;
        const std::vector<LiveWidget*> cs = parts(w);
        if (!cs.empty()) {
            const size_t seen = signature(w, cs);
            if (seen != w.pack.seen) {
                w.pack.seen = seen;
                if (line(w)) place_line(w, cs);
                else if (dock(w)) place_dock(w, cs);
                else if (alone(w)) place_alone(w, cs);
                else if (w.is("MBox")) place_cells(w, cs);
            }
        }
        const bool box = packs(w);
        for (const auto& c : w.children) {
            if (!box && packs(*c) && c->visible()) { // a box in no box takes the size it asks for (0x35C7F0)
                Box b = rect_of(*c);
                const Size a = asked(*c);
                b.w = a.v[0], b.h = a.v[1];
                put(*c, b);
                c->pack.placed[0] = b.w, c->pack.placed[1] = b.h;
            }
            if (!(box && packable(*c))) follow(*c, w);
            draw(*c);
        }
    }

private:
    static size_t signature(const LiveWidget& w, const std::vector<LiveWidget*>& cs) {
        size_t h = 1469598103934665603ull;
        const auto mix = [&h](float v) { h = (h ^ std::hash<float>{}(v)) * 1099511628211ull; };
        const auto mix_pads = [&mix](const Pads& p) { mix(p.l), mix(p.r), mix(p.t), mix(p.b); };
        const Box b = rect_of(w);
        mix(b.w), mix(b.h), mix(num(w, "spacing")), mix_pads(inner(w));
        for (LiveWidget* c : cs) {
            h = (h ^ std::hash<const void*>{}(c)) * 1099511628211ull;
            const Size a = asked(*c);
            mix(a.v[0]), mix(a.v[1]), mix(float(type(*c, 0))), mix(float(type(*c, 1))), mix(float(side(*c))), mix_pads(margin(*c));
        }
        return h | 1;
    }

    // A row or a column (0x4540C8): from the near end, or with the side right or bottom from the far one; the room left is
    // shared by the children with a type along it.
    static void place_line(LiveWidget& w, const std::vector<LiveWidget*>& cs) {
        const int m = w.is("VBox"), a = 1 - m;
        const Box self = rect_of(w);
        const float size[2] = {self.w, self.h}, gap = num(w, "spacing");
        const Pads p = inner(w);
        int expanding = 0;
        float most = 0;
        for (LiveWidget* c : cs) expanding += type(*c, m) != None, most = std::max(most, outer(*c).v[m]);
        const bool even = num(w, "homogeneous") != 0;
        const float share = expanding ? (size[m] - w.pack.request[m]) / float(expanding) : 0.0f;
        float from = front(p, m), to = size[m] - back(p, m);
        for (LiveWidget* c : cs) {
            const Pads mg = margin(*c);
            const Size o = outer(*c);
            Size s = asked(*c);
            float slot = o.v[m], at[2];
            if (even) s.v[m] = most - (front(mg, m) + back(mg, m)), slot = most;
            const int t = type(*c, m), tc = type(*c, a);
            if (t != None) slot += share;
            if (side(*c) >= Right) at[m] = to - slot + front(mg, m), to -= slot + gap;
            else at[m] = from + front(mg, m), from += slot + gap;
            if (t == Fill) s.v[m] += share;
            else if (t != None) at[m] += share * align(t);
            at[a] = front(p, a) + front(mg, a);
            const float room = size[a] - back(p, a) - front(p, a) - o.v[a];
            if (tc == Fill) s.v[a] += room;
            else if (tc != None) at[a] += room * align(tc);
            place(*c, {at[0], at[1], s.v[0], s.v[1]});
        }
    }

    // Each child by itself in the box (0x438F60): a filling one has the whole inside.
    static void place_alone(LiveWidget& w, const std::vector<LiveWidget*>& cs) {
        const Box self = rect_of(w);
        const float size[2] = {self.w, self.h};
        const Pads p = inner(w);
        for (LiveWidget* c : cs) {
            Size s = asked(*c);
            const Size o = outer(*c);
            const Pads mg = margin(*c);
            float at[2];
            for (int i = 0; i < 2; ++i) {
                const float room = size[i] - back(p, i) - front(p, i);
                const int t = type(*c, i);
                if (t == Fill) {
                    at[i] = front(p, i), s.v[i] = room;
                    continue;
                }
                const float by = t != None ? align(t) : side(*c) == (i ? Bottom : Right) ? 1.0f : 0.0f;
                at[i] = front(p, i) + (room - o.v[i]) * by + front(mg, i);
            }
            place(*c, {at[0], at[1], s.v[0], s.v[1]});
        }
    }

    // Each child against a side of the room the ones before it left (0x3F76C8). `extent` is the size of a child and all
    // after it together (0x3F7360): what is over of the room is the expanding children's.
    struct Edges {
        float at[2], end[2];
    };
    static void extents(const std::vector<LiveWidget*>& cs, size_t i, Edges& e, std::vector<Size>& extent, int count[2]) {
        if (i == cs.size()) {
            e = {{1e6f, 1e6f}, {-1e6f, -1e6f}};
            return;
        }
        const Size o = outer(*cs[i]);
        const int s = side(*cs[i]);
        Edges rest = e;
        float at[2] = {e.at[0], e.at[1]};
        const int axis = s == Top || s == Bottom;
        if (s == Right || s == Bottom) rest.end[axis] -= o.v[axis], at[axis] = e.end[axis] - o.v[axis];
        else rest.at[axis] += o.v[axis];
        extents(cs, i + 1, rest, extent, count);
        for (int k = 0; k < 2; ++k) {
            e.at[k] = std::min(rest.at[k], at[k]), e.end[k] = std::max(rest.end[k], at[k] + o.v[k]);
            extent[i].v[k] = e.end[k] - e.at[k];
        }
        if (type(*cs[i], axis) != None) ++count[axis];
        if (count[1 - axis] == 0 && type(*cs[i], 1 - axis) != None) count[1 - axis] = 1;
    }
    static void place_dock(LiveWidget& w, const std::vector<LiveWidget*>& cs) {
        const Box self = rect_of(w);
        const Pads p = inner(w);
        std::vector<Size> extent(cs.size());
        int count[2] = {0, 0};
        Edges whole = {{0, 0}, {w.pack.request[0] - p.l - p.r, w.pack.request[1] - p.t - p.b}};
        extents(cs, 0, whole, extent, count);
        float from[2] = {p.l, p.t}, to[2] = {self.w - p.r, self.h - p.b};
        for (size_t n = 0; n < cs.size(); ++n) {
            LiveWidget& c = *cs[n];
            const Pads mg = margin(c);
            const Size o = outer(c);
            Size s = asked(c);
            const int sd = side(c), axis = sd == Top || sd == Bottom;
            const bool far = sd == Right || sd == Bottom;
            float at[2], extra = 0;
            for (int i = 0; i < 2; ++i) {
                const int t = type(c, i);
                float over = to[i] - from[i] - (i == axis ? extent[n].v[i] : o.v[i]);
                if (i == axis) {
                    over = t == None ? 0.0f : over / float(std::max(count[i], 1));
                    extra = over;
                }
                if (t == Fill) s.v[i] += over;
                const float by = t == None || t == Fill ? 0.0f : align(t);
                if (i == axis && far) at[i] = to[i] - s.v[i] - back(mg, i) - (t == None || t == Fill ? 0.0f : over * (1 - by));
                else at[i] = from[i] + front(mg, i) + over * by;
            }
            if (type(c, axis) != None) --count[axis];
            if (far) to[axis] -= o.v[axis] + extra;
            else from[axis] += o.v[axis] + extra;
            place(c, {at[0], at[1], s.v[0], s.v[1]});
        }
    }

    // A grid (0x4215F0, 0x423900): a column or row is as wide as its widest child, and takes a share of the room left when a
    // child of it has a type along it.
    struct Cells {
        std::vector<float> size[2];
        std::vector<bool> expands[2];
    };
    static Cells cells(const LiveWidget& w, const std::vector<LiveWidget*>& cs) {
        const size_t columns = size_t(std::max(1, int(num(w, "column", 2))));
        Cells g;
        for (size_t n = 0; n < cs.size(); ++n) {
            const size_t cell[2] = {n % columns, n / columns};
            const Size o = outer(*cs[n]);
            for (int i = 0; i < 2; ++i) {
                if (g.size[i].size() <= cell[i]) g.size[i].push_back(0), g.expands[i].push_back(false);
                g.size[i][cell[i]] = std::max(g.size[i][cell[i]], o.v[i]);
                if (type(*cs[n], i) != None) g.expands[i][cell[i]] = true;
            }
        }
        return g;
    }
    static void place_cells(LiveWidget& w, const std::vector<LiveWidget*>& cs) {
        const Box self = rect_of(w);
        const float size[2] = {self.w, self.h}, gap[2] = {num(w, "column_spacing"), num(w, "row_spacing")};
        const Pads p = inner(w);
        const size_t columns = size_t(std::max(1, int(num(w, "column", 2))));
        Cells g = cells(w, cs);
        std::vector<float> at[2];
        for (int i = 0; i < 2; ++i) {
            const auto n = std::count(g.expands[i].begin(), g.expands[i].end(), true);
            float pos = front(p, i);
            for (size_t k = 0; k < g.size[i].size(); ++k) {
                if (g.expands[i][k]) g.size[i][k] += (size[i] - w.pack.request[i]) / float(n);
                at[i].push_back(pos), pos += g.size[i][k] + gap[i];
            }
        }
        for (size_t n = 0; n < cs.size(); ++n) {
            const size_t cell[2] = {n % columns, n / columns};
            const Pads mg = margin(*cs[n]);
            const Size o = outer(*cs[n]);
            Size s = asked(*cs[n]);
            float pos[2];
            for (int i = 0; i < 2; ++i) {
                const float room = g.size[i][cell[i]];
                pos[i] = at[i][cell[i]] + front(mg, i);
                if (!g.expands[i][cell[i]]) continue;
                if (const int t = type(*cs[n], i); t == Fill) s.v[i] = room - front(mg, i) - back(mg, i);
                else pos[i] += (room - o.v[i]) * align(t);
            }
            place(*cs[n], {pos[0], pos[1], s.v[0], s.v[1]});
        }
    }
};

} // namespace

// The faces' fractions are of their parent's size as it was before any packing (the
// program's load, 0x268478): noted when the page is made, before its scripts run; a copy of a
// widget keeps them.
void note_face_sizes(LiveWidget& w) {
    for (const auto& c : w.children) {
        if (is_face(*c) && c->data.rect("geometry") && !c->data.has("pack_pw")) {
            const Box pb = rect_of(w);
            c->set_property("pack_pw", Value::number(pb.w)), c->set_property("pack_ph", Value::number(pb.h));
        }
        note_face_sizes(*c);
    }
}

// A widget's size set: its faces (and theirs) take their share of it at once, so a script reads
// a face's new size on its next line (the license page's information text: its box made as tall
// as the text, then the text's height read for how far it scrolls).
void faces_follow(LiveWidget& w) {
    for (const auto& c : w.children)
        if (is_face(*c)) follow(*c, w), faces_follow(*c);
}

void pack_page(LiveWidget& page, bool online) {
    note_face_sizes(page); // (widgets made since)
    if (online) {
        OnlinePacker::update(page);
        OnlinePacker::draw(page);
        return;
    }
    Packer p;
    p.update(page);
    p.draw(page);
}

} // namespace gt4r::menu
