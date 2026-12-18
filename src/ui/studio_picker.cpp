#include "studio_impl.h"

namespace px {
using namespace ui;
namespace {
size_t shifted(size_t index, int steps, size_t last) {
    return size_t(std::clamp<int64_t>(int64_t(index) + steps, 0, int64_t(last)));
}
} // namespace

void Studio::Impl::selectGate(size_t index) {
    if (index >= branches.size() || index == gate) return;
    gate = index;
    touch();
}

void Studio::Impl::gatePicker(R r) {
    picker = r;
    headerControls.push_back(r);
    const auto name = branchName(branches[gate]);
    if (branches.size() == 1) {
        plate(r, raised, edge, Tokens::control);
        centerText(r, middle(measure, name, r.w - 12, 12, true), {12, primary, true, 1});
        return;
    }
    constexpr float step = Tokens::controlH;
    const R previous{r.x, r.y, step, r.h}, next{r.x + r.w - step, r.y, step, r.h};
    const R value{r.x + step, r.y, r.w - 2 * step, r.h};
    box(r, surface, Tokens::control);
    auto arrow = [&](R part, Act act, Mark mark, bool enabled) {
        if (enabled) {
            hoverBox(part, act);
            hit(part, act);
        }
        add(mark, part, colors[enabled ? primary : muted]);
    };
    arrow(previous, Act::gatePrevious, Mark::leftChevron, gate > 0);
    arrow(next, Act::gateNext, Mark::rightChevron, gate + 1 < branches.size());
    hoverBox(value, Act::gate);
    hit(value, Act::gate);
    const R labelBox = insetRect(value, {2, 0, 14, 0});
    const float size =
        r.w < 164 || measure.advance(name, Tokens::body, true) > labelBox.w ? Tokens::small : Tokens::body;
    // Preserve the voltage and polarity ahead of the repeated symbol on a tight track.
    Text compact = name;
    if (measure.advance(compact, size, true) > labelBox.w && compact.starts_with("V_{GS} = "))
        compact.erase(0, Str("V_{GS} = ").size());
    centerText(labelBox, middle(measure, compact, labelBox.w, size, true), {size, primary, true, 1});
    add(Mark::downChevron, {next.x - 14, r.y, 12, r.h}, colors[muted]);
    for (float dividerX : {value.x, next.x}) line(dividerX, r.y + 1, dividerX, r.y + r.h - 1, edge);
    border(r, edge, Tokens::control);
}

void Studio::Impl::gateMenu() {
    if (!picker.w || branches.size() < 2) {
        s.dismissMenu();
        return;
    }
    constexpr float rowH = Tokens::controlH, pad = 4;
    const float top = Tokens::commandH + 2;
    const size_t capacity = size_t(std::clamp((height - top - 3 * pad) / rowH, 1.f, 12.f));
    const auto count = branches.size();
    auto& list = gateList;
    if (!list.page) {
        list.first = gate - std::min(gate, capacity / 2);
        // Size once on open so the popup stays put as longer labels scroll into view.
        for (Str branch : branches)
            list.span = std::max(list.span, std::ceil(measure.advance(branchName(branch, 15), 12, true)) + 50);
    }
    list.page = std::min(count, capacity);
    list.highlight = std::min(list.highlight, count - 1);
    list.first = std::min({list.first, count - list.page, list.highlight});
    if (list.highlight >= list.first + list.page) list.first = list.highlight - list.page + 1;
    const float span = std::min(list.span, width);
    const R panel{std::clamp(picker.x + (picker.w - span) / 2, 0.f, width - span), top, span,
                  list.page * rowH + 2 * pad};
    menuBox = panel;
    floating(panel, Tokens::control);
    for (size_t j = 0; j < list.page; ++j) {
        const size_t i = list.first + j;
        R row{panel.x + pad, top + pad + rowH * j, span - 2 * pad - (count > list.page ? 5 : 0), rowH};
        if (hovered(row, Act::choice)) box(row, selectedFill, Tokens::pill);
        if (i == list.highlight && (keyboardFocus || i != gate)) border(row, accent, Tokens::pill);
        if (i == gate) {
            line(row.x + 8, row.y + 14, row.x + 12, row.y + 18, shade, 1.6f);
            line(row.x + 12, row.y + 18, row.x + 19, row.y + 10, shade, 1.6f);
        }
        centerText(insetRect(row, {27, 0, 10, 0}), branchName(branches[i], 15),
                   {12, i == gate ? shade : primary, i == gate});
        hit(row, Act::choice, i);
    }
    if (count > list.page) {
        const float trackH = list.page * rowH;
        const float thumb = std::max(16.f, trackH * list.page / count);
        const float offset = (trackH - thumb) * list.first / (count - list.page);
        box({panel.x + span - 6, top + pad + offset, 3, thumb}, gray, 1.5f);
    }
}

void Studio::Impl::gateKey(unsigned vk) {
    auto& list = gateList;
    const auto last = branches.size() - 1;
    if (menu != Act::gate) {
        if (vk == 36 || vk == 35)
            selectGate(vk == 36 ? 0 : last);
        else if (vk == 37 || vk == 39)
            selectGate(shifted(gate, vk == 37 ? -1 : 1, last));
        return;
    }
    if (vk == 27 || vk == 13 || vk == 32 || vk == 9) {
        if (vk == 13 || vk == 32) selectGate(list.highlight);
        s.dismissMenu();
    } else {
        if (vk == 36 || vk == 35)
            list.highlight = vk == 36 ? 0 : last;
        else if (vk >= 37 && vk <= 40)
            list.highlight = shifted(list.highlight, vk < 39 ? -1 : 1, last);
        else if (vk == 33 || vk == 34)
            list.highlight = shifted(list.highlight, (vk == 33 ? -1 : 1) * int(list.page), last);
        else
            return;
    }
    touch();
}

void Studio::Impl::gateWheel(int delta) {
    const int64_t total = int64_t(gateList.remainder) - delta;
    gateList.remainder = int(total % 120);
    const int steps = int(total / 120);
    if (!steps) return;
    if (menu == Act::gate) {
        gateList.first = shifted(gateList.first, steps, branches.size() - gateList.page);
        gateList.highlight = std::clamp(gateList.highlight, gateList.first, gateList.first + gateList.page - 1);
        touch();
    } else
        selectGate(shifted(gate, steps, branches.size() - 1));
}
} // namespace px
