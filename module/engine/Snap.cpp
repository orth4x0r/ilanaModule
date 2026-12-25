#include "Snap.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace ilm::Snap
{
namespace
{
const KindDef* kindOf (const Patch& p, int id)
{
    const auto* m = p.find (id);
    return m != nullptr ? findKind (m->kind) : nullptr;
}

int groupIdOf (const Patch& p, int id)
{
    for (auto& g : p.groups)
        if (std::find (g.members.begin(), g.members.end(), id) != g.members.end()) return g.id;
    return 0;
}

bool isEffect (const KindDef* k) { return k != nullptr && (k->fxType != 0 || k->category == "Effects"); }

PortType outTypeOf (const KindDef* k, const std::string& port)
{
    const int i = k != nullptr ? k->outputIndex (port) : -1;
    return i >= 0 ? k->outputs[(size_t) i].type : PortType::Audio;
}
} // namespace

bool isModulator (const KindDef& kind)
{
    if (kind.category != "Modulators" || kind.id == "macros") return false;
    return std::any_of (kind.outputs.begin(), kind.outputs.end(), [] (auto& o) { return o.type == PortType::Mod; });
}

Links links (const Patch& patch)
{
    Links out;
    std::set<std::pair<int, bool>> taken;
    // A box is looked at once the one it hangs on is settled, so the rounds
    // stop when nothing new holds.
    std::set<int> settled;
    for (auto& m : patch.modules)
        if (m.snapTo <= 0) settled.insert (m.id);
    for (bool again = true; again;)
    {
        again = false;
        for (auto& m : patch.modules)
        {
            if (settled.count (m.id) != 0 || (patch.find (m.snapTo) != nullptr && settled.count (m.snapTo) == 0)) continue;
            settled.insert (m.id);
            again = true;
            const auto* k = findKind (m.kind);
            if (k == nullptr || patch.find (m.snapTo) == nullptr || m.snapTo == m.id) continue;
            if (taken.count ({ m.snapTo, m.snapBelow }) != 0 || groupIdOf (patch, m.id) != groupIdOf (patch, m.snapTo)) continue;
            Link l { m.snapTo, m.snapBelow, false, 0 };
            bool holds = false;
            if (m.snapBelow && isModulator (*k))
            {
                // Up the stack: it must move a box it sits under.
                l.mod = true;
                l.owner = m.snapTo;
                for (int at = m.snapTo; at != 0;)
                {
                    for (auto& c : patch.cables) holds = holds || (c.fromId == m.id && c.toId == at && c.toParam());
                    l.owner = at;
                    const auto up = out.find (at);
                    at = up != out.end() && up->second.mod ? up->second.parent : 0;
                }
            }
            else
                for (auto& c : patch.cables) holds = holds || (c.fromId == m.snapTo && c.toId == m.id && ! c.toParam());
            if (! holds) continue;
            taken.insert ({ m.snapTo, m.snapBelow });
            out[m.id] = l;
        }
    }
    return out; // (a circle never settles: none of its boxes is in)
}

bool shownBySnap (const Links& ls, const Cable& c)
{
    if (c.toParam())
    {
        for (auto it = ls.find (c.fromId); it != ls.end() && it->second.mod; it = ls.find (it->second.parent))
            if (it->second.parent == c.toId) return true;
        return false;
    }
    const auto it = ls.find (c.toId);
    return it != ls.end() && ! it->second.mod && it->second.parent == c.fromId;
}

std::vector<int> withFollowers (const Links& ls, int id)
{
    std::vector<int> all { id };
    for (size_t i = 0; i < all.size(); ++i)
        for (auto& [child, l] : ls)
            if (l.parent == all[i] && std::find (all.begin(), all.end(), child) == all.end()) all.push_back (child);
    return all;
}

int headOf (const Links& ls, int id)
{
    for (auto it = ls.find (id); it != ls.end(); it = ls.find (id)) id = it->second.parent;
    return id;
}

int childOf (const Links& ls, int id, bool below)
{
    for (auto& [child, l] : ls)
        if (l.parent == id && l.below == below) return child;
    return 0;
}

bool undecided (const Patch& patch)
{
    return ! patch.modules.empty()
        && std::all_of (patch.modules.begin(), patch.modules.end(), [] (auto& m) { return m.snapTo == ModuleState::undecided; });
}

void autoSnap (Patch& patch, const std::function<float (int)>& heightOf)
{
    constexpr int mostTargets = 3, mostStacked = 3;
    constexpr float tallest = 760.0f;
    for (auto& m : patch.modules) { m.snapTo = 0; m.snapBelow = false; }
    std::map<int, int> group;
    for (auto& m : patch.modules) group[m.id] = groupIdOf (patch, m.id);

    // Modulators under what they move.
    std::map<int, int> under, stacked; // the box -> what sits right under it; how many modulators it carries
    auto lastUnder = [&under] (int id) { while (under.count (id) != 0) id = under[id]; return id; };
    for (auto& m : patch.modules)
    {
        const auto* k = findKind (m.kind);
        if (k == nullptr || ! isModulator (*k) || group[m.id] != 0) continue;
        std::vector<int> targets;
        for (auto& c : patch.cables)
            if (c.fromId == m.id && c.toParam() && c.toId != m.id && group[c.toId] == 0
                && std::find (targets.begin(), targets.end(), c.toId) == targets.end()) targets.push_back (c.toId);
        if (targets.empty() || (int) targets.size() > mostTargets) continue;
        // (an envelope that shapes the loudness belongs to the amp, whatever else it moves)
        std::stable_sort (targets.begin(), targets.end(), [&] (int a, int b)
        {
            auto rank = [&] (int id) { const auto* t = kindOf (patch, id); return t != nullptr && t->id == "vca" ? 0 : t != nullptr && isModulator (*t) ? 2 : 1; };
            return rank (a) < rank (b);
        });
        for (int t : targets)
        {
            // Not under a box that already hangs under this one.
            int top = t;
            bool circle = t == m.id;
            for (const auto* up = patch.find (t); up != nullptr && up->snapTo > 0; up = patch.find (up->snapTo)) { top = up->snapTo; circle = circle || top == m.id; }
            if (circle || stacked[top] >= mostStacked) continue;
            const int last = lastUnder (t);
            m.snapTo = last;
            m.snapBelow = true;
            under[last] = m.id;
            stacked[top] += 1 + stacked[m.id];
            break;
        }
    }

    // Sound: a cable that is the only way out of one box and into the next.
    std::map<int, int> outs, ins;
    for (auto& c : patch.cables)
        if (! c.toParam() && outTypeOf (kindOf (patch, c.fromId), c.fromPort) == PortType::Audio) { ++outs[c.fromId]; ++ins[c.toId]; }
    std::map<int, float> column; // a stack's height down to and including this box
    std::set<int> beside;
    // In the order the sound runs, so a stack's height is known as it grows.
    std::vector<const Cable*> order;
    std::set<int> done;
    for (bool again = true; again;)
    {
        again = false;
        for (auto& c : patch.cables)
        {
            if (c.toParam() || outs[c.fromId] != 1 || ins[c.toId] != 1 || c.fromId == c.toId || done.count (c.toId) != 0) continue;
            if (outTypeOf (kindOf (patch, c.fromId), c.fromPort) != PortType::Audio) continue;
            const bool waits = ins[c.fromId] == 1 && done.count (c.fromId) == 0
                && std::any_of (patch.cables.begin(), patch.cables.end(), [&] (auto& b) { return ! b.toParam() && b.toId == c.fromId && b.fromId != c.fromId && outs[b.fromId] == 1
                                                                                                && outTypeOf (kindOf (patch, b.fromId), b.fromPort) == PortType::Audio; });
            if (waits) continue;
            done.insert (c.toId);
            again = true;
            order.push_back (&c);
        }
    }
    for (const auto* c : order)
    {
        auto* to = patch.find (c->toId);
        const auto* a = kindOf (patch, c->fromId);
        const auto* b = to != nullptr ? findKind (to->kind) : nullptr;
        if (a == nullptr || b == nullptr || group[c->fromId] != 0 || group[c->toId] != 0 || insideBlockOnly (outTypeOf (a, c->fromPort)) || to->snapTo != 0) continue;
        if (headOf (links (patch), c->fromId) == to->id) continue; // (a feedback loop)
        const bool down = isEffect (a) && (isEffect (b) || b->id == "out") && under.count (c->fromId) == 0;
        if (column.count (c->fromId) == 0) column[c->fromId] = heightOf (c->fromId);
        if (down)
        {
            const float h = column[c->fromId] + seam + heightOf (to->id);
            if (h > tallest) continue; // (a new stack, joined by a cable)
            column[to->id] = h;
            under[c->fromId] = to->id;
        }
        else if (column[c->fromId] > heightOf (c->fromId) + 1.0f) continue; // (halfway down a stack: no step sideways)
        to->snapTo = c->fromId;
        to->snapBelow = down;
    }
}

std::map<int, Point> place (const Links& ls, int head, const std::map<int, Size>& sizes)
{
    std::map<int, Point> at { { head, {} } };
    for (int id : withFollowers (ls, head))
    {
        const auto it = ls.find (id);
        if (id == head || it == ls.end()) continue;
        const auto p = at[it->second.parent];
        const auto size = sizes.count (it->second.parent) != 0 ? sizes.at (it->second.parent) : Size {};
        at[id] = it->second.below ? Point { p.x, p.y + size.h + seam } : Point { p.x + size.w + seam, p.y };
    }
    return at;
}

void arrange (Patch& patch, const Links& ls, const std::map<int, Size>& sizes, float inset)
{
    constexpr float left = 60.0f, top = 60.0f, gapX = 58.0f, gapY = 24.0f, tallest = 760.0f, groupPad = 60.0f;
    // A block moves as one: a snapped family, or a group with its boxes as they are.
    struct Block { std::map<int, Point> at; Size size; bool loose = false; int rank = 0; int group = 0; };
    std::vector<Block> blocks;
    std::map<int, int> blockOf;
    auto sizeOf = [&sizes] (int id) { const auto it = sizes.find (id); return it != sizes.end() ? it->second : Size { 200, 200 }; };
    for (auto& g : patch.groups)
    {
        Block b;
        b.group = g.id;
        float x0 = 1.0e9f, y0 = 1.0e9f, x1 = -1.0e9f, y1 = -1.0e9f;
        for (int id : g.members)
            if (const auto* m = patch.find (id))
            {
                const auto s = sizeOf (id);
                x0 = std::min (x0, m->x); y0 = std::min (y0, m->y);
                x1 = std::max (x1, m->x + s.w); y1 = std::max (y1, m->y + s.h);
            }
        if (x0 > 1.0e8f) continue;
        for (int id : g.members)
            if (const auto* m = patch.find (id)) { b.at[id] = { m->x - x0 + groupPad, m->y - y0 + groupPad }; blockOf[id] = (int) blocks.size(); }
        b.size = g.folded ? Size { 260, 160 } : Size { x1 - x0 + 2 * groupPad, y1 - y0 + 2 * groupPad };
        blocks.push_back (std::move (b));
    }
    for (auto& m : patch.modules)
    {
        if (ls.count (m.id) != 0 || blockOf.count (m.id) != 0) continue;
        Block b;
        b.at = place (ls, m.id, sizes);
        for (auto& [id, p] : b.at)
        {
            const auto s = sizeOf (id);
            b.size = { std::max (b.size.w, p.x + s.w), std::max (b.size.h, p.y + s.h) };
            blockOf[id] = (int) blocks.size();
        }
        const auto* k = findKind (m.kind);
        b.loose = k != nullptr && (isModulator (*k) || k->id == "macros");
        blocks.push_back (std::move (b));
    }
    // Columns: one further right than whatever feeds the block. (A loose
    // modulator waits under the columns; bounded rounds, so a loop ends.)
    for (size_t round = 0; round < blocks.size(); ++round)
    {
        bool moved = false;
        for (auto& c : patch.cables)
        {
            if (c.toParam() || blockOf.count (c.fromId) == 0 || blockOf.count (c.toId) == 0) continue;
            const int a = blockOf[c.fromId], b = blockOf[c.toId];
            if (a == b || blocks[(size_t) a].loose || blocks[(size_t) b].loose) continue;
            if (blocks[(size_t) b].rank > blocks[(size_t) a].rank || blocks[(size_t) a].rank + 1 >= (int) blocks.size()) continue;
            blocks[(size_t) b].rank = blocks[(size_t) a].rank + 1;
            moved = true;
        }
        if (! moved) break;
    }
    // A box nothing feeds sits in the column before the one it feeds.
    for (size_t i = 0; i < blocks.size(); ++i)
    {
        bool fed = false;
        int first = 1 << 20;
        for (auto& c : patch.cables)
        {
            if (c.toParam() || blockOf.count (c.fromId) == 0 || blockOf.count (c.toId) == 0) continue;
            const int a = blockOf[c.fromId], b = blockOf[c.toId];
            if (a == b) continue;
            fed = fed || b == (int) i;
            if (a == (int) i && ! blocks[(size_t) b].loose) first = std::min (first, blocks[(size_t) b].rank);
        }
        if (! fed && first < (1 << 20)) blocks[i].rank = std::max (blocks[i].rank, first - 1);
    }
    auto put = [&] (const Block& b, float x, float y)
    {
        for (auto& [id, p] : b.at)
            if (auto* m = patch.find (id)) { m->x = x + p.x - inset; m->y = y + p.y; }
        for (auto& g : patch.groups)
            if (g.id == b.group && b.group != 0) { g.x = x; g.y = y; }
    };
    int lastRank = 0;
    for (auto& b : blocks) if (! b.loose) lastRank = std::max (lastRank, b.rank);
    // A drawn modulation cable carries its words beside the card it ends on: room for them there.
    constexpr float wordsGap = 92.0f;
    std::vector<float> gapAfter ((size_t) lastRank + 1, gapX);
    for (auto& c : patch.cables)
    {
        if (! c.toParam() || blockOf.count (c.fromId) == 0 || blockOf.count (c.toId) == 0) continue;
        const auto& from = blocks[(size_t) blockOf[c.fromId]];
        const auto& to = blocks[(size_t) blockOf[c.toId]];
        if (&from == &to || to.loose) continue;
        const int column = ! from.loose && from.rank > to.rank ? to.rank : to.rank - 1; // (it ends on the side it comes from)
        if (column >= 0) gapAfter[(size_t) column] = wordsGap;
    }
    float x = left, right = left;
    for (int rank = 0; rank <= lastRank; ++rank)
    {
        float y = top, width = 0.0f;
        for (auto& b : blocks)
        {
            if (b.loose || b.rank != rank) continue;
            if (y > top && y + b.size.h > top + tallest) { x += width + gapY; y = top; width = 0.0f; } // (a second column)
            // (a small first box, Notes In, hangs level with its cable, not in the corner)
            const float drop = rank == 0 && y == top && b.at.size() == 1 && b.size.h < 200.0f && lastRank > 0 ? 62.0f : 0.0f;
            put (b, x, y + drop);
            y += drop + b.size.h + gapY;
            width = std::max (width, b.size.w);
        }
        if (width > 0.0f) { right = std::max (right, x + width); x += width + gapAfter[(size_t) rank]; }
    }
    // Loose modulators in a row, each as high up as the boxes over it leave room.
    const float rowWidth = std::max (right, left + 1000.0f);
    auto lowest = [&] (float x0, float x1)
    {
        float y = top - 40.0f;
        for (auto& b : blocks)
            if (! b.loose)
                for (auto& [id, p] : b.at)
                    if (const auto* m = patch.find (id); m != nullptr && m->x + inset < x1 + gapY && m->x + inset + sizeOf (id).w > x0 - gapY)
                        y = std::max (y, m->y + sizeOf (id).h + (b.group != 0 ? groupPad : 0.0f));
        return y + 40.0f;
    };
    float lx = left, rowTop = 0.0f, rowBottom = 0.0f;
    for (auto& b : blocks)
    {
        if (! b.loose) continue;
        if (lx > left && lx + b.size.w > rowWidth) { lx = left; rowTop = rowBottom + gapY; }
        const float y = std::max (rowTop, lowest (lx, lx + b.size.w));
        put (b, lx, y);
        lx += b.size.w + gapY;
        rowBottom = std::max (rowBottom, y + b.size.h);
    }
}
} // namespace ilm::Snap
